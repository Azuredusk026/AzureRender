#include "app/ViewExecution.hpp"

#include "render/RecordingWorkerPool.hpp"
#include "render/RenderGraph.hpp"
#include "render/RenderMath.hpp"
#include "rhi/VulkanRhi.hpp"
#include "rhi/WorkerCommandPools.hpp"
#include "rhi/GraphQueueSubmission.hpp"

#include <algorithm>
#include <functional>
#include <stdexcept>
#include <utility>

namespace azurerender {

ViewRecordingMetrics recordView(
    RenderGraph& graph,
    rhi::VulkanCommandRecorder& commandRecorder,
    rhi::VulkanCommandRecorder& serialSceneRecorder,
    rhi::WorkerCommandPools& workerCommandPools,
    RecordingWorkerPool& recordingWorkers,
    const ViewRecordingRequest& request) {
    using internal::vkCheck;
    using Clock = std::chrono::steady_clock;
    auto commandBuffer = request.commandBuffer;

    std::string graphError;
    if (!graph.compile(graphError, request.graphicsFamily, request.computeFamily)) throw std::runtime_error(graphError);
    if (graph.needsResourceRealization()) {
        if (!request.transientResources || request.submission == 0)
            throw std::logic_error("Virtual view resources require a pool and a submission");
        graph.realizeResources(*request.transientResources, request.submission);
    }
    if (graph.usesComputeQueue()) {
        if (!request.queues || !request.setCommandBuffer) throw std::logic_error("Missing view queue recorder");
        request.queues->begin(commandBuffer);
    }
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkCheck(vkBeginCommandBuffer(commandBuffer, &beginInfo), "vkBeginCommandBuffer");
    if (request.timestamps.pool != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(
            commandBuffer,
            request.timestamps.pool,
            0,
            request.timestamps.frameQueryCount + 2 * request.timestamps.maximumTimedPasses);
        vkCmdWriteTimestamp(
            commandBuffer,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            request.timestamps.pool,
            0);
    }

    std::vector<std::vector<VkCommandBuffer>> recordedPasses(graph.passes().size());
    std::vector<RecordingWorkerPool::Task> recordingTasks;
    std::size_t recordingTaskCount = 0;
    if (!request.parallelRecordingDisabled) {
        for (const auto& pass : graph.passes())
            if (pass.parallelRecording)
                recordingTaskCount += std::max<std::size_t>(1, pass.recordingChunks.size());
    }
    recordingTasks.reserve(recordingTaskCount);
    std::vector<RenderGraph::PassId> recordingOrder;
    if (!request.parallelRecordingDisabled) {
        recordingOrder.reserve(graph.executionOrder().size());
        for (const auto pass : graph.executionOrder())
            if (graph.passes()[pass].parallelRecording && (!graph.usesComputeQueue() || graph.passes()[pass].queue == RenderGraphQueue::Graphics))
                recordingOrder.push_back(pass);
    }
    for (const auto pass : recordingOrder) {
        const auto chunkCount = std::max<std::size_t>(1, graph.passes()[pass].recordingChunks.size());
        recordedPasses[pass].resize(chunkCount, VK_NULL_HANDLE);
        for (std::size_t chunk = 0; chunk < chunkCount; ++chunk) {
            recordingTasks.push_back([&, pass, chunk](std::size_t worker) {
                const auto secondary = workerCommandPools.allocate(request.frameIndex, worker);
                VkCommandBufferInheritanceInfo inheritance{
                    VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
                inheritance.renderPass = graph.passes()[pass].renderPass.renderPass;
                inheritance.framebuffer = graph.passes()[pass].renderPass.framebuffer;
                VkCommandBufferBeginInfo secondaryBegin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
                secondaryBegin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                if (inheritance.renderPass != VK_NULL_HANDLE)
                    secondaryBegin.flags |= VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
                secondaryBegin.pInheritanceInfo = &inheritance;
                vkCheck(vkBeginCommandBuffer(secondary, &secondaryBegin), "vkBeginCommandBuffer(worker)");
                rhi::VulkanCommandRecorder workerRecorder(secondary, true);
                if (graph.passes()[pass].recordingChunks.empty()) graph.passes()[pass].recordCommands(workerRecorder);
                else graph.passes()[pass].recordingChunks[chunk](workerRecorder);
                vkCheck(vkEndCommandBuffer(secondary), "vkEndCommandBuffer(worker)");
                recordedPasses[pass][chunk] = secondary;
            });
        }
    }
    const auto workerStart = Clock::now();
    recordingWorkers.runAdaptive(std::move(recordingTasks));
    std::function<void(RenderGraph::PassId, bool)> passTiming;
    std::vector<int> passSlots;
    if (request.timestamps.passNames) {
        auto& names = *request.timestamps.passNames;
        names.clear();
        passSlots.assign(graph.passes().size(), -1);
        for (const auto pass : graph.executionOrder()) {
            if (names.size() == request.timestamps.maximumTimedPasses) break;
            passSlots[pass] = static_cast<int>(names.size());
            names.push_back(graph.passes()[pass].name);
        }
        passTiming = [&](RenderGraph::PassId pass, bool begin) {
            const int slot = passSlots[pass];
            if (slot < 0) return;
            const auto query = request.timestamps.frameQueryCount + 2 * static_cast<unsigned>(slot) + (begin ? 0 : 1);
            commandRecorder.writeTimestamp(request.timestamps.pool, query, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        };
    }
    const auto executionStart = Clock::now();
    graph.execute(&commandRecorder, [&](RenderGraph::PassId pass) {
        if (recordedPasses[pass].empty()) {
            if (request.parallelRecordingDisabled && pass < request.scenePassCount
                && graph.passes()[pass].recordCommands) {
                const auto& scenePass = graph.passes()[pass];
                if (scenePass.graphicsPass) serialSceneRecorder.beginRenderPass(scenePass.renderPass);
                scenePass.recordCommands(serialSceneRecorder);
                if (scenePass.graphicsPass) serialSceneRecorder.endRenderPass();
                return true;
            }
            return false;
        }
        const auto& graphics = graph.passes()[pass].renderPass;
        if (graphics.renderPass != VK_NULL_HANDLE) {
            VkRenderPassBeginInfo renderBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
            renderBegin.renderPass = graphics.renderPass;
            renderBegin.framebuffer = graphics.framebuffer;
            renderBegin.renderArea.extent = graphics.extent;
            renderBegin.clearValueCount = static_cast<std::uint32_t>(graphics.clearValues.size());
            renderBegin.pClearValues = graphics.clearValues.data();
            vkCmdBeginRenderPass(commandBuffer, &renderBegin, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);
        }
        vkCmdExecuteCommands(commandBuffer, static_cast<std::uint32_t>(recordedPasses[pass].size()), recordedPasses[pass].data());
        serialSceneRecorder.invalidatePipelineBindings();
        if (graphics.renderPass != VK_NULL_HANDLE) vkCmdEndRenderPass(commandBuffer);
        return true;
    }, request.parallelRecordingDisabled, passTiming, [&](RenderGraphQueue queue) -> rhi::ICommandRecorder& {
        const auto next = request.queues->select(queue == RenderGraphQueue::AsyncCompute);
        if (commandBuffer != next) {
            commandBuffer = next;
            commandRecorder.setCommandBuffer(next);
            serialSceneRecorder.setCommandBuffer(next);
            request.setCommandBuffer(next);
        }
        return commandRecorder;
    });

    ViewRecordingMetrics metrics;
    if (request.timestamps.pool != VK_NULL_HANDLE) {
        const auto executionEnd = Clock::now();
        using Milliseconds = std::chrono::duration<double, std::milli>;
        metrics.preparationMilliseconds = Milliseconds(workerStart - request.recordingStart).count();
        metrics.workerMilliseconds = Milliseconds(executionStart - workerStart).count();
        metrics.executionMilliseconds = Milliseconds(executionEnd - executionStart).count();
        metrics.recordingMilliseconds = Milliseconds(Clock::now() - request.recordingStart).count();
        for (const auto& buffers : recordedPasses) {
            if (!buffers.empty()) ++metrics.workerPasses;
            metrics.workerChunks += buffers.size();
        }
    }
    vkCheck(vkEndCommandBuffer(commandBuffer), "vkEndCommandBuffer");
    return metrics;
}

} // namespace azurerender
