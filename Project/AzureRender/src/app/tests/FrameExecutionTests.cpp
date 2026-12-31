#include "app/FrameExecutionSlots.hpp"
#include "app/FrameStatistics.hpp"
#include "app/CpuFrameTimer.hpp"

#include <cstdio>
#include <type_traits>

namespace {
template<class T> T handle(std::uintptr_t value) {
    if constexpr (std::is_pointer_v<T>) return reinterpret_cast<T>(value);
    else return static_cast<T>(value);
}

void require(bool condition) {
    if (!condition) throw std::runtime_error("Frame execution contract violated");
}

template<class F> void rejects(F call) {
    try { call(); } catch (const std::logic_error&) { return; }
    throw std::runtime_error("Unexpected frame state transition");
}

struct Submission {
    VkQueue queue;
    VkCommandBuffer primary;
    VkSemaphore wait, signal;
    VkFence fence;
};

struct Trace {
    std::uintptr_t next = 100;
    int pools = 0, semaphores = 0, resets = 0, drains = 0;
    bool drainedBeforeDestroy = true;
    std::size_t failAt = 0;
    std::vector<Submission> calls;
} trace;
} // namespace

// Exercise the same queue segmentation code as the host, including failures
// after an earlier submission has signalled a binary semaphore.
extern "C" {
VKAPI_ATTR VkResult VKAPI_CALL vkCreateCommandPool(VkDevice, const VkCommandPoolCreateInfo* info,
    const VkAllocationCallbacks*, VkCommandPool* pool) {
    require(info->queueFamilyIndex == 1 || info->queueFamilyIndex == 3);
    *pool = handle<VkCommandPool>(trace.next++);
    ++trace.pools;
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyCommandPool(VkDevice, VkCommandPool, const VkAllocationCallbacks*) {
    --trace.pools;
    if (trace.failAt > 1 && !trace.drains) trace.drainedBeforeDestroy = false;
}
VKAPI_ATTR VkResult VKAPI_CALL vkResetCommandPool(VkDevice, VkCommandPool, VkCommandPoolResetFlags) {
    ++trace.resets;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkAllocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo* info,
    VkCommandBuffer* buffer) {
    require(info->commandBufferCount == 1 && info->level == VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    *buffer = handle<VkCommandBuffer>(trace.next++);
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateSemaphore(VkDevice, const VkSemaphoreCreateInfo*,
    const VkAllocationCallbacks*, VkSemaphore* semaphore) {
    *semaphore = handle<VkSemaphore>(trace.next++);
    ++trace.semaphores;
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroySemaphore(VkDevice, VkSemaphore, const VkAllocationCallbacks*) {
    --trace.semaphores;
    if (trace.failAt > 1 && !trace.drains) trace.drainedBeforeDestroy = false;
}
VKAPI_ATTR VkResult VKAPI_CALL vkBeginCommandBuffer(VkCommandBuffer, const VkCommandBufferBeginInfo*) {
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkEndCommandBuffer(VkCommandBuffer) { return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL vkDeviceWaitIdle(VkDevice) {
    ++trace.drains;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue queue, std::uint32_t count, const VkSubmitInfo* info,
    VkFence fence) {
    require(count == 1 && info->commandBufferCount == 1);
    require(info->waitSemaphoreCount == 1 && info->signalSemaphoreCount == 1);
    trace.calls.push_back({queue, *info->pCommandBuffers, *info->pWaitSemaphores,
                           *info->pSignalSemaphores, fence});
    return trace.calls.size() == trace.failAt ? VK_ERROR_DEVICE_LOST : VK_SUCCESS;
}
}

namespace {
void checkFrameHistory() {
    using namespace std::chrono_literals;
    azurerender::FrameStatistics totals;
    totals.frameSlotWaitMilliseconds = 4;
    totals.acquireMilliseconds = 2;
    totals.submitMilliseconds = 1;
    totals.presentMilliseconds = 1;
    totals.preloadMs = 1;
    totals.rendererCommitMs = 2;
    totals.rendererFallbackMs = .25;
    const std::vector<double> burst{5, 6};
    const std::vector<double> single{7};
    const azurerender::CpuFrameIntervals first{24ms, 6ms, 1ms, 4ms, 2ms, 3ms, 6., 4., true};
    const auto cost = totals.completed(first, {1., 2.}, &burst);
    require(cost.workMs == 22 && cost.waitMs == 2);
    require(totals.workStagesMs.back() == std::array<double, 6>{6, 1, 4, 2, 3, 6});
    require(totals.levelPollTimesMs.back() == std::array<double, 5>{1, 2, 1.75, .25, 1});
    require(totals.sceneFrameTimesMs.back().back() == 1);
    const azurerender::CpuFrameIntervals next{17ms, 3ms, 0ms, 1ms, 2ms, 3ms, totals.waitsMs(), 0., false};
    totals.completed(next, {2}, &single);
    for (std::size_t i = 1; i < totals.capacity; ++i) totals.completed(next, {}, nullptr);
    require(totals.completedCpuFrames == totals.capacity + 1);
    require(totals.cpuFrameMilliseconds == 24 + 17 * totals.capacity);
    require(totals.workSamplesMs.size() == totals.capacity && totals.totalSamplesMs.size() == totals.capacity &&
            totals.waitSamplesMs.size() == totals.capacity && totals.physicsStepCounts.size() == totals.capacity &&
            totals.workStagesMs.size() == totals.capacity && totals.sceneFrameTimesMs.size() == totals.capacity &&
            totals.levelPollTimesMs.size() == totals.capacity);
    require(totals.sceneFrameTimesMs.front().back() == 0);
    require(totals.hostTimesMs.size() == totals.capacity && totals.frameNumbers.size() == totals.capacity);
    require(totals.hostTimesMs.front().back() == 8);
    require(totals.levelPollTimesMs.front() == std::array<double, 5>{1, 0, 0, 0, 2});
    require(totals.physicsSamplesMs.size() == 1 && totals.physicsSamplesMs.front() == 7);
    require(totals.physicsStepCounts.front() == 1 && totals.physicsStepCounts.back() == 0);
    totals.completed(next, {}, nullptr);
    require(totals.physicsSamplesMs.empty());
}

void checkHostFramePhases() {
    using namespace std::chrono_literals;
    using Timer = azurerender::CpuFrameTimer;
    using Stage = Timer::Stage;
    azurerender::FrameStatistics cpu;
    azurerender::FramePacingHistory pacing;
    const Timer::Time start{};
    Timer disabled(nullptr, 1, start);
    disabled.end(Stage::SlotWait, start + 3ms);
    disabled.presented(pacing, true);
    require(disabled.complete(false, 0, {}, nullptr).workMs == 0);
    {
        Timer canceled(&cpu, 2, start);
        canceled.end(Stage::SlotWait, start + 3ms);
        canceled.end(Stage::Acquire, start + 4ms);
    }
    require(cpu.frameAttempts == 1 && cpu.waitsMs() == 4 && cpu.frameNumbers.empty());
    Timer rendered(&cpu, 3, start);
    auto now = start;
    for (const auto phase : {Stage::SlotWait, Stage::Synchronize, Stage::Poll, Stage::Snapshot,
                             Stage::Acquire, Stage::Panels, Stage::Scene, Stage::Renderer, Stage::Ui,
                             Stage::Bindings, Stage::Screen, Stage::Cameras, Stage::BeginCommands,
                             Stage::Record, Stage::Submit, Stage::Publish, Stage::Readback, Stage::Present}) {
        now += phase == Stage::Screen ? 5ms : 1ms;
        rendered.end(phase, now);
    }
    const auto result = rendered.complete(false, 0, {}, nullptr, now + 2ms);
    require(cpu.frameAttempts == 2 && cpu.completedCpuFrames == 1 && cpu.frameNumbers.back() == 3);
    require(result.waitMs == 4 && result.workMs == 20 && cpu.waitsMs() == 8);
    require(cpu.workStagesMs.back() == std::array<double, 6>{1, 1, 1, 1, 1, 15});
    require(cpu.hostTimesMs.back() == azurerender::CpuFrameIntervals::HostTimes{1,1,1,1,5,1,1,1,1,2});

    pacing.select(60);
    pacing.select(60);
    pacing.select(30);
    pacing.waited(12ms);
    require(pacing.effective == 30 && pacing.rateChanges == 1 && pacing.waitFrames == 1 && pacing.waitMs == 12);
    pacing.presented(3, start, true);
    pacing.presented(4, start + 10ms, true);
    pacing.presented(5, start + 21ms, false);
    pacing.presented(6, start + 33ms, true);
    require(pacing.returnFrames.size() == 1 && pacing.returnFrames.back() == 4 && pacing.intervals.back() == 10);
    for (unsigned i = 1; i <= 8193; ++i) pacing.presented(i + 6, start + 33ms + i * 2ms, true);
    require(pacing.intervals.size() == 8192 && pacing.intervals.front() == 2 && pacing.returnFrames.front() == 8);
}
}

int main() {
    checkFrameHistory();
    checkHostFramePhases();
    using azurerender::detail::FrameExecutionSlots;
    rejects([] { FrameExecutionSlots empty(0); (void)empty; });
    {
        FrameExecutionSlots frames(2);
        const auto device = handle<VkDevice>(1);
        const auto graphics = handle<VkQueue>(2), compute = handle<VkQueue>(3);
        const auto a = handle<VkCommandBuffer>(4), b = handle<VkCommandBuffer>(5);
        const auto acquire = handle<VkSemaphore>(6), present = handle<VkSemaphore>(7);
        const auto fence = handle<VkFence>(8);
        const VkPipelineStageFlags wait = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        info.waitSemaphoreCount = info.signalSemaphoreCount = 1;
        info.pWaitSemaphores = &acquire;
        info.pWaitDstStageMask = &wait;
        info.pSignalSemaphores = &present;
        auto submit = [&] { return frames.submit(graphics, compute, info, fence); };
        auto split = [&] {
            auto& lanes = frames.segments(device, 1, 3);
            lanes.begin(frames.primary());
            const auto middle = lanes.select(true);
            require(middle != frames.primary() && lanes.select(true) == middle);
            require(lanes.select(false) != middle);
            frames.recorded(frames.primary());
        };
        frames.retire(0); // Acquisition returned out of date.
        frames.retire(0);
        require(!frames.active() && frames.submitted() == 0 && trace.calls.empty());
        rejects([&] { (void)submit(); });
        rejects([&] { frames.recorded(a); });
        frames.begin(0, a);
        rejects([&] { frames.recorded(b); });
        rejects([&] { (void)submit(); });
        require(!frames.ready(0) && trace.calls.empty());
        frames.abandon();
        frames.begin(0, a);
        rejects([&] { frames.begin(1, b); });
        rejects([&] { frames.retire(0); });
        split();
        require(frames.ready(0) && !frames.ready(1));
        rejects([&] { frames.recorded(a); });
        rejects([&] { (void)frames.segments(device, 1, 3); });
        info.waitSemaphoreCount = 2;
        rejects([&] { (void)submit(); });
        info.waitSemaphoreCount = 1;
        info.pWaitDstStageMask = nullptr;
        rejects([&] { (void)submit(); });
        info.pWaitDstStageMask = &wait;
        require(trace.calls.empty() && frames.active() && frames.submitted() == 0);
        frames.abandon();
        frames.abandon();
        require(!frames.active() && !trace.pools && !trace.semaphores);
        require(!frames.ready(0));
        for (std::size_t fail : {1u, 2u}) {
            trace.failAt = fail;
            trace.calls.clear();
            frames.begin(0, a);
            split();
            require(submit() == VK_ERROR_DEVICE_LOST);
            require(trace.calls.size() == fail && trace.drains == (fail == 1 ? 0 : 1));
            require(trace.drainedBeforeDestroy && !trace.pools && !trace.semaphores);
            require(!frames.active() && !frames.submitted() && !frames.completed());
        }
        trace.failAt = 0;
        trace.calls.clear();
        frames.begin(0, a);
        split();
        require(submit() == VK_SUCCESS && trace.calls.size() == 3);
        const auto& calls = trace.calls;
        require(calls[0].queue == graphics && calls[1].queue == compute && calls[2].queue == graphics);
        require(calls[0].primary == a && calls[0].wait == acquire && calls[2].signal == present);
        require(calls[0].signal == calls[1].wait && calls[1].signal == calls[2].wait);
        require(!calls[0].fence && !calls[1].fence && calls[2].fence == fence);
        frames.begin(1, b);
        rejects([&] { (void)submit(); });
        frames.recorded(b);
        require(submit() == VK_SUCCESS && calls.size() == 4 && calls.back().primary == b);
        require(frames.submitted() == 2 && frames.completed() == 0);
        require(!frames.pendingSlot(0) && frames.pendingSlot(1) == 0 && frames.pendingSlot(2) == 1);
        rejects([&] { (void)frames.pendingSlot(3); });
        rejects([&] { frames.begin(0, a); });
        frames.retire(0);
        require(frames.completed() == 1);
        require(!frames.pendingSlot(1) && frames.pendingSlot(2) == 1);
        frames.begin(0, a);
        rejects([&] { (void)frames.pendingSlot(2); });
        split();
        require(trace.resets == 2 && trace.semaphores == 2);
        require(submit() == VK_SUCCESS && frames.submitted() == 3);
        require(!frames.pendingSlot(1) && frames.pendingSlot(2) == 1 && frames.pendingSlot(3) == 0);
        frames.retireAll(); // Device idle before rebuilding the swapchain.
        frames.retire(1);
        require(frames.completed() == 3);
        require(!frames.pendingSlot(2) && !frames.pendingSlot(3));
        frames.begin(1, b);
        frames.recorded(b);
        require(submit() == VK_SUCCESS && frames.submitted() == 4);
        frames.retireAll();
    }
    require(!trace.pools && !trace.semaphores && trace.drains == 1);
    std::printf("Frame execution passed: %zu successful segments, %d drains, %d pool resets\n",
                trace.calls.size(), trace.drains, trace.resets);
}
