#include "app/ViewExecution.hpp"

#include "render/RecordingWorkerPool.hpp"
#include "render/RenderGraph.hpp"
#include "render/RenderMath.hpp"
#include "rhi/VulkanRhi.hpp"
#include "rhi/WorkerCommandPools.hpp"
#include "rhi/GraphQueueSubmission.hpp"

#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <utility>

namespace azurerender {

ViewRecording::ViewRecording(RenderFrameBindings& bindings, VkCommandBuffer primary, bool serial,
                             rhi::DynamicRenderingCommands dispatch, bool countSubmissions)
    : bindings_(bindings), primary_(primary), serial_(serial),
      primaryRecorder_(primary, false, dispatch), serialRecorder_(primary, true, dispatch) {
    if (!primary || bindings.commands || bindings.commandBuffer || bindings.submissionCounters)
        throw std::logic_error("Expected a free view and an active primary command buffer");
    bindings.commandBuffer = primary;
    bindings.commands = serial ? &serialRecorder_ : &primaryRecorder_;
    bindings.submissionCounters = countSubmissions ? &counters_ : nullptr;
}

ViewRecording::~ViewRecording() {
    bindings_.commands = nullptr;
    bindings_.commandBuffer = VK_NULL_HANDLE;
    bindings_.submissionCounters = nullptr;
}

ViewRecordingMetrics ViewRecording::record(
    RenderGraph& graph,
    rhi::WorkerCommandPools& workerCommandPools,
    RecordingWorkerPool& recordingWorkers,
    const ViewRecordingRequest& request) {
    using internal::vkCheck;
    if (consumed_) throw std::logic_error("View recording already consumed");
    consumed_ = true;
    RecordingWorkerPool::ViewScope scope(recordingWorkers);
    auto commandBuffer = primary_;
    auto& commandRecorder = primaryRecorder_;
    auto& serialSceneRecorder = serialRecorder_;
    const auto mode = recordingMode(serial_, std::getenv("AZURERENDER_RECORDING_MODE"));
    using Microseconds = std::chrono::duration<double, std::micro>;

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

    const bool split = graph.usesComputeQueue();
    const auto eligible = recordingWorkload(graph.passes(), graph.executionOrder(), split);
    const bool bounded = scope.history.useExecutionBound(mode, request.submission);
    const bool learn = !bounded && mode == RecordingMode::Automatic && request.submission && eligible.chunks >= 2;
    const RecordingKey key{&workerCommandPools, request.transientResources,
        learn ? recordingSignature(graph.passes(), graph.executionOrder(), split) : 0,
        request.scenePassCount, eligible.chunks, request.graphicsFamily, request.computeFamily,
        request.timestamps.pool != VK_NULL_HANDLE};
    const bool secondaryMode = !bounded && scope.history.begin(mode, key, request.submission);
    // A graph with no eligible chunks still uses the default primary recorder
    // and chunk callbacks in secondary mode.
    const bool standard = mode == RecordingMode::Secondary;
    const bool inlineScene = !standard && !secondaryMode;
    const auto planningStart = learn && secondaryMode ? Clock::now() : Clock::time_point{};
    double measured = 0, longestUnsplit = 0;
    std::vector<std::vector<VkCommandBuffer>> recordedPasses;
    std::vector<RecordingWorkerPool::Task> recordingTasks;
    std::vector<RenderGraph::PassId> recordingOrder;
    if (secondaryMode) {
        recordedPasses.resize(graph.passes().size());
        recordingTasks.reserve(eligible.chunks);
        recordingOrder.reserve(eligible.passes);
        for (const auto pass : graph.executionOrder())
            if (recordingChunkCount(graph.passes()[pass], graph.usesComputeQueue()))
                recordingOrder.push_back(pass);
    }
    for (const auto pass : recordingOrder) {
        const auto chunkCount = recordingChunkCount(graph.passes()[pass], graph.usesComputeQueue());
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
    if (secondaryMode) {
        if (standard) recordingWorkers.runAdaptive(std::move(recordingTasks));
        else recordingWorkers.runWithCaller(std::move(recordingTasks));
    }
    const auto workerEnd = learn && secondaryMode ? Clock::now() : workerStart;
    if (learn && secondaryMode) measured = Microseconds(workerEnd - planningStart).count();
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
    }
    const bool raw = inlineScene && std::any_of(graph.executionOrder().begin(), graph.executionOrder().end(),
        [&](auto id) { return graph.passes()[id].record || graph.passes()[id].recordMember; });
    if (raw || request.timestamps.passNames) {
        passTiming = [&](RenderGraph::PassId pass, bool begin) {
            if (begin && raw && (graph.passes()[pass].record || graph.passes()[pass].recordMember))
                serialSceneRecorder.invalidatePipelineBindings();
            if (!request.timestamps.passNames) return;
            const int slot = passSlots[pass];
            if (slot < 0) return;
            const auto query = request.timestamps.frameQueryCount + 2 * static_cast<unsigned>(slot) + (begin ? 0 : 1);
            commandRecorder.writeTimestamp(request.timestamps.pool, query, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        };
    }
    const auto executionStart = Clock::now();
    graph.execute(&commandRecorder, [&](RenderGraph::PassId pass) {
        const auto& scenePass = graph.passes()[pass];
        if (!secondaryMode || recordedPasses[pass].empty()) {
            if (standard) return false;
            const bool scene = pass < request.scenePassCount;
            const bool sample = learn && !secondaryMode && recordingChunkCount(scenePass, split);
            if (secondaryMode || (!scene && !sample)) {
                serialSceneRecorder.invalidatePipelineBindings();
                return false;
            }
            auto& recorder = scene ? serialSceneRecorder : commandRecorder;
            const auto before = sample ? Clock::now() : Clock::time_point{};
            if (scenePass.graphicsPass) recorder.beginRenderPass(scenePass.renderPass);
            scenePass.recordCommands(recorder);
            if (scenePass.graphicsPass) recorder.endRenderPass();
            if (sample) {
                const auto elapsed = Microseconds(Clock::now() - before).count();
                measured += elapsed;
                if (scenePass.recordingChunks.size() <= 1) longestUnsplit = std::max(longestUnsplit, elapsed);
            }
            if (!scene || scenePass.afterRenderPass) serialSceneRecorder.invalidatePipelineBindings();
            return true;
        }
        const auto before = learn ? Clock::now() : Clock::time_point{};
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
        if (!standard) commandRecorder.invalidatePipelineBindings();
        serialSceneRecorder.invalidatePipelineBindings();
        if (graphics.renderPass != VK_NULL_HANDLE) vkCmdEndRenderPass(commandBuffer);
        if (learn) measured += Microseconds(Clock::now() - before).count();
        return true;
    }, inlineScene, passTiming, [&](RenderGraphQueue queue) -> rhi::ICommandRecorder& {
        const auto next = request.queues->select(queue == RenderGraphQueue::AsyncCompute);
        if (commandBuffer != next) {
            commandBuffer = next;
            commandRecorder.setCommandBuffer(next);
            serialSceneRecorder.setCommandBuffer(next);
            bindings_.commandBuffer = next;
            request.setCommandBuffer(next);
        }
        return commandRecorder;
    });

    ViewRecordingMetrics metrics;
    const auto executionEnd = (bounded || request.timestamps.pool) ? Clock::now() : Clock::time_point{};
    if (request.timestamps.pool != VK_NULL_HANDLE) {
        metrics.usedExecutionBound = bounded;
        metrics.eligible = eligible;
        metrics.eligibleMicroseconds = measured;
        metrics.usedSecondary = secondaryMode;
        using Milliseconds = std::chrono::duration<double, std::milli>;
        // Preserve the default timing boundary, including timestamp slot setup.
        const auto dispatchEnd = standard ? executionStart : workerEnd;
        metrics.preparationMilliseconds = Milliseconds((workerStart - start_) + (executionStart - dispatchEnd)).count();
        metrics.workerMilliseconds = Milliseconds(dispatchEnd - workerStart).count();
        metrics.executionMilliseconds = Milliseconds(executionEnd - executionStart).count();
        metrics.recordingMilliseconds = Milliseconds(Clock::now() - start_).count();
        for (const auto& buffers : recordedPasses) {
            if (!buffers.empty()) ++metrics.workerPasses;
            metrics.workerChunks += buffers.size();
        }
    }
    vkCheck(vkEndCommandBuffer(commandBuffer), "vkEndCommandBuffer");
    if (bounded) scope.history.finishBound(request.submission, Microseconds(executionEnd - executionStart).count());
    else scope.history.finish(measured, longestUnsplit);
    scope.commit();
    return metrics;
}

} // namespace azurerender
