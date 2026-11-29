#include "support/VulkanComputeFixture.hpp"
#include "render/GpuStableKeySort.hpp"
#include "resources/BinaryFile.hpp"
#include "rhi/QueueOwnership.hpp"
#include "rhi/GraphQueueSubmission.hpp"
#include "render/RenderGraph.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <vector>

using namespace azurerender;
using test::vkRequire;

namespace {
using Record = std::array<std::uint32_t, 2>;
constexpr unsigned count = 32768;
constexpr VkDeviceSize recordBytes = sizeof(Record) * count;
constexpr VkDeviceSize copyBytes = 32ULL * 1024 * 1024;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Commands {
    VkDevice device;
    VkCommandPool pool{};
    explicit Commands(VkDevice d, std::uint32_t family) : device(d) {
        VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        info.queueFamilyIndex = family;
        vkRequire(vkCreateCommandPool(device, &info, nullptr, &pool), "create command pool");
    }
    ~Commands() { vkDestroyCommandPool(device, pool, nullptr); }
    template<class RecordCommands>
    VkCommandBuffer record(RecordCommands recordCommands) {
        VkCommandBuffer command{};
        VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        info.commandPool = pool;
        info.commandBufferCount = 1;
        vkRequire(vkAllocateCommandBuffers(device, &info, &command), "allocate command");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vkRequire(vkBeginCommandBuffer(command, &begin), "begin command");
        rhi::VulkanCommandRecorder recorder(command);
        recordCommands(command, recorder);
        vkRequire(vkEndCommandBuffer(command), "end command");
        return command;
    }
};

struct Resources {
    test::VulkanComputeFixture& host;
    std::vector<rhi::GpuBuffer> buffers;
    VkSemaphore ready{};
    VkQueryPool timers{};
    explicit Resources(test::VulkanComputeFixture& h) : host(h) { buffers.reserve(5); }
    void open() {
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        vkRequire(vkCreateSemaphore(host.device, &info, nullptr, &ready), "create semaphore");
        VkQueryPoolCreateInfo queries{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        queries.queryType = VK_QUERY_TYPE_TIMESTAMP;
        queries.queryCount = 4;
        vkRequire(vkCreateQueryPool(host.device, &queries, nullptr, &timers), "create timestamps");
    }
    rhi::GpuBuffer buffer(VkDeviceSize size, VkBufferUsageFlags flags, bool mapped) {
        buffers.push_back(host.allocator.createBuffer(size, flags, mapped));
        return buffers.back();
    }
    ~Resources() {
        vkDeviceWaitIdle(host.device);
        if (timers) vkDestroyQueryPool(host.device, timers, nullptr);
        if (ready) vkDestroySemaphore(host.device, ready, nullptr);
        for (auto& buffer : buffers) host.allocator.destroyBuffer(buffer);
    }
};

void submit(VkQueue queue, VkCommandBuffer command, VkSemaphore wait = {}, VkSemaphore signal = {}) {
    const VkPipelineStageFlags first = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submission.commandBufferCount = 1;
    submission.pCommandBuffers = &command;
    if (wait) {
        submission.waitSemaphoreCount = 1;
        submission.pWaitSemaphores = &wait;
        submission.pWaitDstStageMask = &first;
    }
    if (signal) {
        submission.signalSemaphoreCount = 1;
        submission.pSignalSemaphores = &signal;
    }
    vkRequire(vkQueueSubmit(queue, 1, &submission, VK_NULL_HANDLE), "submit queue work");
}

struct DeviceIdleGuard {
    VkDevice device;
    ~DeviceIdleGuard() { vkDeviceWaitIdle(device); }
};

double median(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values.at(values.size() / 2);
}

void graphTransfer(test::VulkanComputeFixture& host, bool dedicated) {
    const auto computeFamily = dedicated ? host.computeFamily : host.family;
    Resources resources(host);
    constexpr VkDeviceSize bytes = 4096;
    const auto source = resources.buffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    const auto temp = resources.buffer(bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);
    const auto destination = resources.buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    auto* words = static_cast<std::uint32_t*>(source.mapped);
    for (unsigned i = 0; i < bytes / sizeof(*words); ++i) words[i] = 3127u * i;
    host.allocator.flush(source, 0, bytes);
    VkCommandBuffer current{};
    const VkBufferCopy region{0, 0, bytes};
    RenderGraph graph;
    const auto src = graph.importBuffer("upload", {source.buffer, 0, bytes, VK_PIPELINE_STAGE_HOST_BIT,
        VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_HOST_WRITE_BIT});
    const auto buffer = graph.importBuffer("gpu", {temp.buffer, 0, bytes});
    const auto dst = graph.importBuffer("readback", {destination.buffer, 0, bytes});
    const auto upload = graph.addCommandPass("upload", [&](auto&) { vkCmdCopyBuffer(current, source.buffer, temp.buffer, 1, &region); });
    graph.use(upload, src, RenderGraphUsage::TransferSrc, false);
    graph.use(upload, buffer, RenderGraphUsage::TransferDst, true);
    const auto read = graph.addCommandPass("async-copy", [&](auto&) { vkCmdCopyBuffer(current, temp.buffer, destination.buffer, 1, &region); });
    graph.setQueue(read, RenderGraphQueue::AsyncCompute);
    graph.use(read, buffer, RenderGraphUsage::TransferSrc, false);
    graph.use(read, dst, RenderGraphUsage::TransferDst, true);
    std::string error;
    require(graph.compile(error, host.family, computeFamily), error.c_str());
    require(graph.usesComputeQueue() == dedicated, "Unexpected queue routing");
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = host.pool;
    allocate.commandBufferCount = 1;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    VkCommandBuffer first{};
    vkRequire(vkAllocateCommandBuffers(host.device, &allocate, &first), "allocate graph primary");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkRequire(vkBeginCommandBuffer(first, &begin), "begin graph primary");
    current = first;
    rhi::VulkanCommandRecorder recorder(current);
    rhi::GraphQueueSubmission chain(host.device, host.family, computeFamily);
    if (dedicated) chain.begin(first);
    graph.execute(&recorder, {}, false, {}, [&](RenderGraphQueue queue) -> rhi::ICommandRecorder& {
        current = chain.select(queue == RenderGraphQueue::AsyncCompute);
        recorder.setCommandBuffer(current);
        return recorder;
    });
    recorder.bufferBarrier({destination.buffer, 0, bytes, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
    vkRequire(vkEndCommandBuffer(current), "end graph");
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    info.pCommandBuffers = &first;
    info.commandBufferCount = 1;
    const auto result = dedicated ? chain.submit(host.queue, host.computeQueue, info, VK_NULL_HANDLE)
                                  : vkQueueSubmit(host.queue, 1, &info, VK_NULL_HANDLE);
    vkRequire(result, "submit render graph");
    vkRequire(vkQueueWaitIdle(host.queue), "join render graph");
    host.allocator.invalidate(destination, 0, bytes);
    require(std::memcmp(source.mapped, destination.mapped, bytes) == 0, "Render graph readback mismatch");
    vkFreeCommandBuffers(host.device, host.pool, 1, &first);
    std::cout << "Render graph queue data verified (" << (dedicated ? "dedicated" : "unified") << ")\n";
}

void run(test::VulkanComputeFixture& host, const std::vector<char>& shader) {
    const bool separate = host.computeQueue != VK_NULL_HANDLE;
    const auto computeFamily = separate ? host.computeFamily : host.family;
    const auto computeQueue = separate ? host.computeQueue : host.queue;
    Commands graphics(host.device, host.family), compute(host.device, computeFamily);
    Resources resources(host);
    resources.open();
    const auto upload = resources.buffer(recordBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    const auto input = resources.buffer(recordBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
    const auto output = resources.buffer(recordBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    const auto copySource = resources.buffer(copyBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false);
    const auto copyDest = resources.buffer(copyBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, false);

    // Unique reversed keys make every output word independently checkable.
    auto* records = static_cast<Record*>(upload.mapped);
    for (unsigned i = 0; i < count; ++i) records[i] = {count - 1 - i, i};
    host.allocator.flush(upload, 0, recordBytes);
    GpuStableKeySort sort(*host.backend, count, 1, shader);
    DeviceIdleGuard guard{host.device};

    rhi::BufferBarrierDesc use{input.buffer, 0, recordBytes, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT};
    rhi::QueueOwnershipBarriers<rhi::BufferBarrierDesc> transfer{use, use};
    if (separate) transfer = rhi::splitQueueOwnership(use, {host.family, computeFamily});
    const auto publish = graphics.record([&](VkCommandBuffer cmd, auto& rec) {
        VkBufferCopy copy{0, 0, recordBytes};
        vkCmdCopyBuffer(cmd, upload.buffer, input.buffer, 1, &copy);
        vkCmdFillBuffer(cmd, copySource.buffer, 0, copyBytes, 0x86a28f11);
        rec.bufferBarrier({copySource.buffer, 0, copyBytes, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT});
        rec.bufferBarrier(transfer.release);
    });
    const auto acquire = compute.record([&](VkCommandBuffer, auto& rec) {
        if (separate) rec.bufferBarrier(transfer.acquire);
    });
    submit(host.queue, publish, {}, resources.ready);
    submit(computeQueue, acquire, resources.ready);
    vkRequire(vkDeviceWaitIdle(host.device), "finish ownership transfer");

    const auto copy = graphics.record([&](VkCommandBuffer cmd, auto& rec) {
        rec.bufferBarrier({copyDest.buffer, 0, copyBytes, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT});
        vkCmdResetQueryPool(cmd, resources.timers, 0, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, resources.timers, 0);
        const VkBufferCopy region{0, 0, copyBytes};
        vkCmdCopyBuffer(cmd, copySource.buffer, copyDest.buffer, 1, &region);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, resources.timers, 1);
    });
    const auto sorted = compute.record([&](VkCommandBuffer cmd, auto& rec) {
        VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memory.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        memory.dstAccessMask = memory.srcAccessMask;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0, 1, &memory, 0, nullptr, 0, nullptr);
        vkCmdResetQueryPool(cmd, resources.timers, 2, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, resources.timers, 2);
        const auto result = sort.record(rec, 0, input, {count});
        rec.bufferBarrier({result.buffer->buffer, 0, recordBytes, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT});
        const VkBufferCopy region{0, 0, recordBytes};
        vkCmdCopyBuffer(cmd, result.buffer->buffer, output.buffer, 1, &region);
        rec.bufferBarrier({output.buffer, 0, recordBytes, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                           VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, resources.timers, 3);
    });

    std::vector<double> serialMs, concurrentMs, overlapMs;
    for (unsigned round = 0; round < 22; ++round) {
        const bool concurrent = separate && (round % 2 != 0);
        const auto begin = std::chrono::steady_clock::now();
        submit(host.queue, copy, {}, concurrent ? VK_NULL_HANDLE : resources.ready);
        submit(computeQueue, sorted, concurrent ? VK_NULL_HANDLE : resources.ready);
        vkRequire(vkDeviceWaitIdle(host.device), "finish timed workload");
        const auto wallMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        std::array<std::uint64_t, 4> ticks{};
        vkRequire(vkGetQueryPoolResults(host.device, resources.timers, 0, 4, sizeof(ticks), ticks.data(),
                                        sizeof(ticks[0]), VK_QUERY_RESULT_64_BIT), "read queue timings");
        host.allocator.invalidate(output, 0, recordBytes);
        auto* actual = static_cast<const Record*>(output.mapped);
        for (unsigned i = 0; i < count; ++i)
            require(actual[i] == Record{i, count - 1 - i}, "Cross-queue input or sorted readback corrupted");
        if (round < 4) continue;
        (concurrent ? concurrentMs : serialMs).push_back(wallMs);
        if (concurrent && ticks[1] >= ticks[0] && ticks[3] >= ticks[2]) {
            // GPU durations have queue-local origins. Complete wall time includes both submissions.
            const auto workMs = ((ticks[1] - ticks[0]) + (ticks[3] - ticks[2])) * double(host.properties.limits.timestampPeriod) / 1e6;
            overlapMs.push_back(std::max(0.0, workMs - wallMs));
        }
    }
    std::cout << std::fixed << std::setprecision(4) << "device=" << host.properties.deviceName
        << " graphicsFamily=" << host.family << " computeFamily=" << computeFamily << " records=" << count
        << " copyBytes=" << copyBytes << " serialMedianMs=" << median(serialMs);
    if (!concurrentMs.empty()) std::cout << " concurrentMedianMs=" << median(concurrentMs);
    if (!overlapMs.empty()) std::cout << " overlapLowerBoundMedianMs=" << median(overlapMs);
    std::cout << '\n';
}
} // namespace

int main(int argc, char** argv) try {
    VkQueueFamilyProperties unified{};
    unified.queueCount = 1;
    unified.timestampValidBits = 64;
    unified.queueFlags = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    require(rhi::dedicatedComputeFamily({unified}, 0) == VK_QUEUE_FAMILY_IGNORED,
            "A unified device must keep its single-queue route");
    require(argc == 2, "Expected the existing stable sort shader");
    test::VulkanComputeFixture host(true, false, false, false, false, false, false, false, false, {}, true);
    graphTransfer(host, false);
    if (host.computeQueue) graphTransfer(host, true);
    run(host, readBinaryFile(argv[1]));
    require(host.errors.load() == 0, "Queue ownership validation reported an error");
    require(host.allocator.statistics().liveBuffers == 0, "Queue workload leaked buffers");
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
