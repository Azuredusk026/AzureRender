#pragma once

#include "rhi/GraphQueueSubmission.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace azurerender::detail {

// The caller retires a slot only after its fence has signalled. Acquisition may
// exit early, so the pending submission starts only when recording begins.
class FrameExecutionSlots final {
public:
    explicit FrameExecutionSlots(std::size_t count) : slots_(count) {
        if (count == 0) throw std::invalid_argument("Frame execution needs at least one slot");
    }

    std::uint64_t submitted() const noexcept { return submitted_; }
    std::uint64_t completed() const noexcept { return completed_; }
    bool active() const noexcept { return active_.has_value(); }

    void retire(std::size_t index) {
        if (active()) throw std::logic_error("Cannot retire while recording");
        completed_ = std::max(completed_, slots_.at(index).lastSubmission);
    }

    void retireAll() noexcept { completed_ = submitted_; }

    void begin(std::size_t index, VkCommandBuffer primary) {
        if (active() || !primary || slots_.at(index).lastSubmission > completed_)
            throw std::logic_error("Frame slot is busy or missing its command buffer");
        active_ = index;
        primary_ = primary;
    }

    std::size_t index() const { return active_.value(); }
    VkCommandBuffer primary() const {
        if (!active()) throw std::logic_error("No active frame");
        return primary_;
    }

    rhi::GraphQueueSubmission& segments(VkDevice device, std::uint32_t graphics, std::uint32_t compute) {
        auto& queue = slots_[index()].queue;
        if (!queue) queue = std::make_unique<rhi::GraphQueueSubmission>(device, graphics, compute);
        return *queue;
    }

    VkResult submit(VkQueue graphics, VkQueue compute, VkSubmitInfo info, VkFence fence) {
        // GraphQueueSubmission supplies one first-stage mask for the WSI wait.
        if (info.waitSemaphoreCount > 1 ||
            (info.waitSemaphoreCount && (!info.pWaitSemaphores || !info.pWaitDstStageMask)))
            throw std::invalid_argument("Expected at most one complete image acquisition wait");
        auto& slot = slots_[index()];
        info.commandBufferCount = 1;
        info.pCommandBuffers = &primary_;
        const VkResult result = slot.queue && slot.queue->pending()
            ? slot.queue->submit(graphics, compute, info, fence)
            : vkQueueSubmit(graphics, 1, &info, fence);
        if (result == VK_SUCCESS) {
            slot.lastSubmission = ++submitted_;
            active_.reset();
        } else {
            // GraphQueueSubmission drains any already submitted prefix. The
            // associated binary semaphore may still be signalled.
            abandon();
        }
        return result;
    }

    void abandon() noexcept {
        if (!active()) return;
        slots_[*active_].queue.reset();
        active_.reset();
    }

private:
    struct Slot {
        std::unique_ptr<rhi::GraphQueueSubmission> queue;
        std::uint64_t lastSubmission = 0;
    };
    std::vector<Slot> slots_;
    std::optional<std::size_t> active_;
    VkCommandBuffer primary_ = VK_NULL_HANDLE;
    std::uint64_t submitted_ = 0;
    std::uint64_t completed_ = 0;
};

} // namespace azurerender::detail
