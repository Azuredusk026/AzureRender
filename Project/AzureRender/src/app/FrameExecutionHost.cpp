#include "app/FrameExecutionHost.hpp"
#include "app/DeviceSwapchainHost.hpp"
#include "app/FramePreparationPolicy.hpp"
#include "app/FrameExecutionSlots.hpp"
#include "app/ViewExecution.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/TransientResourcePool.hpp"
#include "rhi/VulkanResult.hpp"
#include "rhi/WorkerCommandPools.hpp"

#include <cstdlib>
#include <stdexcept>
#include <utility>
#include <vector>

namespace azurerender {
using rhi::vkCheck;

struct FrameExecutionHost::State {
    FrameExecutionDevice device;
    bool serial;
    bool parallelPreparation;
    struct PrimaryPool {
        VkDevice owner;
        VkCommandPool handle = VK_NULL_HANDLE;
        ~PrimaryPool() {
            if (handle) vkDestroyCommandPool(owner, handle, nullptr);
        }
    } pool;
    std::vector<VkCommandBuffer> primary;
    detail::FrameExecutionSlots slots;
    std::unique_ptr<TransientResourcePool> resources;
    std::unique_ptr<rhi::WorkerCommandPools> secondary;
    RecordingWorkerPool workers{4};

    State(FrameExecutionDevice input, std::size_t count, bool disableParallel)
        : device(input), serial(disableParallel),
          parallelPreparation(parallelScenePreparation(disableParallel,
              std::getenv("AZURERENDER_PARALLEL_SCENE_PREPARATION"))),
          pool{input.device}, primary(count), slots(count) {}
};

FrameExecutionHost::State& FrameExecutionHost::requireOpen() {
    if (!state_) throw std::logic_error("Frame execution is closed");
    return *state_;
}

FrameExecutionHost::FrameExecutionHost() = default;
FrameExecutionHost::~FrameExecutionHost() { close(); }

void FrameExecutionHost::open(FrameExecutionDevice device, std::size_t slots, bool disableParallelRecording) {
    if (state_ || !device.device || !device.graphics || !slots || slots > UINT32_MAX)
        throw std::invalid_argument("Invalid frame execution configuration");
    auto state = std::make_unique<State>(device, slots, disableParallelRecording);
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = device.graphicsFamily;
    VkCommandPool pool = VK_NULL_HANDLE;
    vkCheck(vkCreateCommandPool(device.device, &poolInfo, nullptr, &pool), "vkCreateCommandPool");
    state->pool.handle = pool;
    state->secondary = std::make_unique<rhi::WorkerCommandPools>(
        device.device, device.graphicsFamily, slots, state->workers.recordingThreadCount());
    VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocation.commandPool = pool;
    allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocation.commandBufferCount = static_cast<std::uint32_t>(slots);
    vkCheck(vkAllocateCommandBuffers(device.device, &allocation, state->primary.data()), "vkAllocateCommandBuffers");
    state_ = std::move(state);
}

void FrameExecutionHost::close() noexcept {
    if (!state_) return;
    if (completed() != submitted()) vkDeviceWaitIdle(state_->device.device);
    abandon();
    state_.reset();
}

VkCommandPool FrameExecutionHost::commandPool() const noexcept {
    return state_ ? state_->pool.handle : VK_NULL_HANDLE;
}

bool FrameExecutionHost::usesSplitQueue() const noexcept {
    return state_ && state_->device.compute && state_->device.computeFamily != state_->device.graphicsFamily;
}

RecordingWorkerPool* FrameExecutionHost::preparationWorkers() const noexcept {
    return state_ && state_->parallelPreparation ? &state_->workers : nullptr;
}

std::uint64_t FrameExecutionHost::submitted() const noexcept {
    return state_ ? state_->slots.submitted() : 0;
}

std::uint64_t FrameExecutionHost::completed() const noexcept {
    return state_ ? state_->slots.completed() : 0;
}

void FrameExecutionHost::retire(std::size_t slot) {
    requireOpen().slots.retire(slot);
    if (state_->resources) state_->resources->retireFrame(completed());
}

void FrameExecutionHost::waitForSubmission(const FrameSynchronization& sync, std::uint64_t serial) {
    if (const auto slot = requireOpen().slots.pendingSlot(serial)) {
        sync.waitSlot(*slot, "vkWaitForFences(view readback)");
        retire(*slot);
    }
}

void FrameExecutionHost::retireAll(bool trim) {
    if (!state_) return;
    state_->slots.retireAll();
    if (state_->resources) {
        state_->resources->retireFrame(completed());
        if (trim) state_->resources->trim();
    }
}

void FrameExecutionHost::resetWorkers(std::size_t slot, VkFence signalledFence) {
    requireOpen().secondary->resetFrame(slot, signalledFence);
}

ViewRecording FrameExecutionHost::begin(std::size_t slot, RenderFrameBindings& bindings,
                                        rhi::DynamicRenderingCommands dispatch, bool countSubmissions) {
    const auto primary = requireOpen().primary.at(slot);
    state_->slots.begin(slot, primary);
    try {
        vkCheck(vkResetCommandBuffer(primary, 0), "vkResetCommandBuffer");
        return ViewRecording(bindings, primary, state_->serial, dispatch, countSubmissions);
    } catch (...) {
        state_->slots.abandon();
        throw;
    }
}

ViewRecordingMetrics FrameExecutionHost::record(RenderGraph& graph, ViewRecording& recording,
                                                 ViewRecordingRequest request) {
    auto& state = requireOpen();
    if (recording.primary() != state.slots.primary()) throw std::logic_error("Wrong active view command buffer");
    request.frameIndex = state.slots.index();
    request.submission = nextSubmission();
    if (!state.resources) state.resources = std::make_unique<TransientResourcePool>(state.device.allocator);
    request.transientResources = state.resources.get();
    const auto& device = state.device;
    request.queues = nullptr;
    request.graphicsFamily = request.computeFamily = VK_QUEUE_FAMILY_IGNORED;
    if (usesSplitQueue()) {
        request.queues = &state.slots.segments(device.device, device.graphicsFamily, device.computeFamily);
        request.graphicsFamily = device.graphicsFamily;
        request.computeFamily = device.computeFamily;
    }
    auto metrics = recording.record(graph, *state.secondary, state.workers, request);
    state.slots.recorded(recording.primary());
    return metrics;
}

std::uint64_t FrameExecutionHost::submit(FrameSynchronization& sync, std::uint32_t imageIndex) {
    auto& state = requireOpen();
    // A slot mismatch or incomplete graph must never reset the presentation fence.
    if (!state.slots.ready(sync.slot())) throw std::logic_error("Frame slot has no completed recording");
    VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    sync.prepareSubmit(submission, imageIndex);
    const auto& device = state.device;
    const auto result = state.slots.submit(device.graphics, device.compute, submission, sync.fence());
    if (result != VK_SUCCESS && state.resources) state.resources->abandonFrame(nextSubmission());
    vkCheck(result, "vkQueueSubmit");
    return submitted();
}

void FrameExecutionHost::abandon() noexcept {
    if (!state_ || !state_->slots.active()) return;
    state_->slots.abandon();
    if (state_->resources) state_->resources->abandonFrame(nextSubmission());
}

} // namespace azurerender
