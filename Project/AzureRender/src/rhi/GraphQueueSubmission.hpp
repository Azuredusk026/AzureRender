#pragma once

#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <string>
#include <stdexcept>
#include <vector>

namespace azurerender::rhi {

// One instance belongs to a frame slot. Reuse it only after the slot fence retires.
class GraphQueueSubmission final {
public:
    GraphQueueSubmission(VkDevice device, std::uint32_t graphics, std::uint32_t compute)
        : device_(device), families_{graphics, compute} {}
    GraphQueueSubmission(const GraphQueueSubmission&) = delete;
    GraphQueueSubmission& operator=(const GraphQueueSubmission&) = delete;
    ~GraphQueueSubmission() {
        for (auto semaphore : semaphores_) vkDestroySemaphore(device_, semaphore, nullptr);
        for (auto pool : pools_) if (pool) vkDestroyCommandPool(device_, pool, nullptr);
    }

    void begin(VkCommandBuffer primary) {
        for (auto pool : pools_) if (pool) check(vkResetCommandPool(device_, pool, 0));
        used_ = {};
        segments_.clear();
        segments_.push_back({0, primary});
    }

    VkCommandBuffer select(bool compute) {
        const std::size_t lane = compute ? 1 : 0;
        if (segments_.back().lane == lane) return segments_.back().command;
        check(vkEndCommandBuffer(segments_.back().command));
        if (!pools_[lane]) {
            VkCommandPoolCreateInfo info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
            info.queueFamilyIndex = families_[lane];
            check(vkCreateCommandPool(device_, &info, nullptr, &pools_[lane]));
        }
        if (used_[lane] == commands_[lane].size()) {
            VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
            info.commandPool = pools_[lane];
            info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            info.commandBufferCount = 1;
            VkCommandBuffer command{};
            check(vkAllocateCommandBuffers(device_, &info, &command));
            commands_[lane].push_back(command);
        }
        if (semaphores_.size() < segments_.size()) {
            VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            VkSemaphore semaphore{};
            check(vkCreateSemaphore(device_, &info, nullptr, &semaphore));
            semaphores_.push_back(semaphore);
        }
        const auto command = commands_[lane][used_[lane]++];
        VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(command, &beginInfo));
        segments_.push_back({lane, command});
        return command;
    }

    bool pending() const noexcept { return !segments_.empty(); }
    VkResult submit(VkQueue graphics, VkQueue compute, VkSubmitInfo external, VkFence fence) {
        const VkPipelineStageFlags all = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        for (std::size_t i = 0; i < segments_.size(); ++i) {
            auto info = external;
            info.commandBufferCount = 1;
            info.pCommandBuffers = &segments_[i].command;
            if (i == 0 && info.waitSemaphoreCount) info.pWaitDstStageMask = &all;
            if (i) {
                info.waitSemaphoreCount = 1;
                info.pWaitSemaphores = &semaphores_[i-1];
                info.pWaitDstStageMask = &all;
            }
            const bool last = i + 1 == segments_.size();
            if (!last) {
                info.signalSemaphoreCount = 1;
                info.pSignalSemaphores = &semaphores_[i];
            }
            const auto result = vkQueueSubmit(segments_[i].lane ? compute : graphics, 1, &info, last ? fence : VK_NULL_HANDLE);
            if (result != VK_SUCCESS) {
                // Earlier segments can own live command buffers and transient leases.
                if (i) vkDeviceWaitIdle(device_);
                segments_.clear();
                return result;
            }
        }
        segments_.clear();
        return VK_SUCCESS;
    }
private:
    static void check(VkResult result) {
        if (result != VK_SUCCESS) throw std::runtime_error("Render graph queue recording failed: " + std::to_string(result));
    }
    struct Segment { std::size_t lane; VkCommandBuffer command; };
    VkDevice device_;
    std::array<std::uint32_t, 2> families_;
    std::array<VkCommandPool, 2> pools_{};
    std::array<std::vector<VkCommandBuffer>, 2> commands_;
    std::array<std::size_t, 2> used_{};
    std::vector<Segment> segments_;
    std::vector<VkSemaphore> semaphores_;
};
} // namespace azurerender::rhi
