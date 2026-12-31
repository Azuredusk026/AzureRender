#include "app/ViewExecution.hpp"
#include "render/ViewTimestamps.hpp"
#include "app/FrameStatistics.hpp"
#include "render/RenderGraph.hpp"
#include "render/graph/RenderGraphSnapshot.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/TransientResourcePool.hpp"
#include "rhi/WorkerCommandPools.hpp"
#include "support/VulkanComputeFixture.hpp"

#include <array>

using namespace azurerender;
using test::vkRequire;

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void exercise(test::VulkanComputeFixture& host) {
    TransientResourcePool pool(host.allocator);
    RecordingWorkerPool workers(1);
    rhi::WorkerCommandPools workerPools(host.device, host.family, 1, 1);
    ViewTimestamps timings(2);
    timings.open(host.device, host.timestampBits, host.properties.limits.timestampPeriod, true);
    std::array<VkCommandBuffer, 3> commands{};
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = host.pool;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = static_cast<std::uint32_t>(commands.size());
    vkRequire(vkAllocateCommandBuffers(host.device, &allocate, commands.data()), "allocate view commands");
    auto readback = host.allocator.createBuffer(256, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    auto release = std::unique_ptr<void, std::function<void(void*)>>(&host, [&](void*) {
        host.allocator.destroyBuffer(readback);
    });
    FrameStatistics totals;
    const auto record = [&](unsigned frame) {
        const auto command = commands[frame - 1];
        const auto stamps = timings.prepare((frame - 1) % 2, true);
        RenderGraph graph;
        const auto scratch = graph.createTransientBuffer("view-stage", 256,
            VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        const auto fill = graph.addCommandPass("write", [&](auto& rec) {
            if (stamps.pool) rec.writeTimestamp(stamps.pool, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            vkCmdFillBuffer(command, graph.buffer(scratch), 0, 256, frame);
            if (stamps.pool) rec.writeTimestamp(stamps.pool, 2, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        });
        graph.use(fill, scratch, RenderGraphUsage::TransferDst, true);
        const auto copy = graph.addCommandPass("readback", [&](auto& rec) {
            const VkBufferCopy range{0, 0, 256};
            vkCmdCopyBuffer(command, graph.buffer(scratch), readback.buffer, 1, &range);
            rec.bufferBarrier({readback.buffer, 0, 256, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                               VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
            if (stamps.pool) rec.writeTimestamp(stamps.pool, 3, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        });
        graph.use(copy, scratch, RenderGraphUsage::TransferSrc, false);
        graph.markSideEffect(copy);
        RenderFrameBindings bindings{};
        {
            ViewRecording recording(bindings, command, frame == 2, {}, frame != 2);
            check(bindings.commands && bindings.commandBuffer == command, "Primary view unavailable");
            check((bindings.submissionCounters != nullptr) == (frame != 2), "Wrong recording diagnostics");
            if (bindings.submissionCounters) bindings.submissionCounters->instances = frame;
            auto* recorder = bindings.commands;
            bool busy = false;
            try { ViewRecording nested(bindings, command, false, {}, false); }
            catch (const std::logic_error&) { busy = true; }
            check(busy && bindings.commands == recorder, "Another recording replaced a live view");
            ViewRecordingRequest request{};
            request.timestamps = stamps;
            request.transientResources = &pool;
            request.submission = frame;
            const auto metrics = recording.record(graph, workerPools, workers, request);
            totals.recorded(metrics, recording.counters());
            check(recording.counters().instances == (frame == 2 ? 0 : frame), "Counters crossed submissions");
            bool rejected = false;
            try { recording.record(graph, workerPools, workers, request); }
            catch (const std::logic_error&) { rejected = true; }
            check(rejected, "Reused recording began an executable command buffer twice");
        }
        check(!bindings.commandBuffer && !bindings.commands && !bindings.submissionCounters,
              "View retained command pointers beyond recording");
        const auto view = graph.snapshot();
        check(view.realized && view.resources.at(scratch).slot == 0, "Missing realized view buffer");
        check(view.executionOrder == graph.executionOrder() && view.passes.at(copy).sideEffect,
              "Graph snapshot does not describe the submitted work");
        check(view.edges.size() == 1 && view.edges.front().resource == scratch && !view.barriers.empty(),
              "Missing write to readback dependency or barrier");
        return graph.buffer(scratch);
    };
    const auto submitAndRead = [&](unsigned frame) {
        VkFence fence{};
        VkFenceCreateInfo create{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        vkRequire(vkCreateFence(host.device, &create, nullptr, &fence), "create view fence");
        bool inFlight = false;
        auto close = std::unique_ptr<void, std::function<void(void*)>>(&fence, [&](void*) {
            if (inFlight) vkQueueWaitIdle(host.queue);
            vkDestroyFence(host.device, fence, nullptr);
        });
        VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submission.commandBufferCount = 1;
        submission.pCommandBuffers = &commands[frame - 1];
        vkRequire(vkQueueSubmit(host.queue, 1, &submission, fence), "submit view");
        inFlight = true;
        const auto slot = (frame - 1) % 2;
        timings.submitted(slot, {frame});
        vkRequire(vkWaitForFences(host.device, 1, &fence, VK_TRUE, 10000000000ULL), "retire view");
        inFlight = false;
        const auto sample = timings.retire(slot);
        check(sample && sample->submission.frame == frame && !timings.oldest(), "Incorrect timestamp retirement");
        if (host.timestampBits) {
            check(sample->complete && sample->frameMs >= 0 && sample->passes.size() == 2 &&
                      sample->passes[0].name == "write" && sample->passes[0].milliseconds >= 0 &&
                      sample->passes[1].name == "readback" && sample->passes[1].milliseconds >= 0,
                  "Missing Vulkan view timestamps");
            std::cout << "Retired two pass intervals on frame " << frame << '\n';
        }
        host.allocator.invalidate(readback, 0, 256);
        const auto* pixels = static_cast<const std::uint32_t*>(readback.mapped);
        for (unsigned i = 0; i < 64; ++i) check(pixels[i] == frame, "Wrong virtual buffer payload");
        pool.retireFrame(frame);
    };
    const auto first = record(1);
    const auto abandoned = record(2);
    check(!timings.oldest(), "An unsubmitted graph published timestamps");
    check(first && first != abandoned, "Outstanding submissions shared a lease");
    pool.abandonFrame(2);
    pool.trim();
    check(pool.liveCount() == 1, "An abandoned frame retired another submission");
    submitAndRead(1);
    check(record(3) == first, "A completed lease was not reused");
    submitAndRead(3);
    check(totals.frames == 3 && totals.instances == 4, "Incorrect recording totals");
    pool.trim();
    check(pool.liveCount() == 0, "Completed allocations remain live");
}
}

int main() try {
    test::VulkanComputeFixture host(true);
    exercise(host);
    check(host.errors.load() == 0, "Validation error during host graph execution");
    check(host.allocator.statistics().liveBuffers == 0, "Host graph leaked a buffer");
    std::cout << "Three host graph recordings, two completed readbacks, one abandoned submission\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
