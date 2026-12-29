#pragma once

#include "render/RenderGraphBlackboard.hpp"
#include "rhi/LocalRead.hpp"

#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>

namespace azurerender {
namespace rhi { class ICommandRecorder; }
struct RenderSettings;

struct SceneSubmissionCounters {
    std::uint64_t indirectDrawCalls = 0;
    std::uint64_t instances = 0;
    std::uint64_t visibleInstances = 0;
    std::uint64_t drawCalls = 0;
    std::uint64_t descriptorSetBinds = 0;
    std::uint64_t pipelineBinds = 0;
    std::uint64_t pushConstantUpdates = 0;
};

// Capturable recording state for one slot. The owner keeps its attachments
// alive until retirement. Recorder and counter pointers are borrowed.
struct RenderFrameBindings {
    std::uint32_t currentFrame = 0;
    std::uint32_t imageIndex = 0;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    rhi::ICommandRecorder* commands = nullptr;
    VkFramebuffer sceneFramebuffer = VK_NULL_HANDLE;
    VkImage sceneDepthImage = VK_NULL_HANDLE;
    VkImageView sceneDepthView = VK_NULL_HANDLE;
    VkImageView sceneDepthAttachmentView = VK_NULL_HANDLE;
    // Single-sample destinations in material order: HDR, normal, display mask.
    std::array<VkImage, 3> sceneColorImages{};
    std::array<VkImageView, 3> sceneColorViews{};
    const RenderSettings* renderSettings = nullptr;
    VkQueryPool timestampQueryPool = VK_NULL_HANDLE;
    bool gpuTimingEnabled = false;
    SceneSubmissionCounters* submissionCounters = nullptr;
    rhi::LocalReadReport* localReadReport = nullptr;
};

// Declaration scope only. A frozen recording never captures a dangling board.
struct RenderFrameContext final {
    const RenderFrameBindings& recording;
    RenderGraphBlackboard& blackboard;

    RenderFrameContext(const RenderFrameBindings& bindings, RenderGraphBlackboard& board) noexcept
        : recording(bindings), blackboard(board) {}
    RenderFrameContext(const RenderFrameBindings&&, RenderGraphBlackboard&) = delete;
    RenderFrameContext(const RenderFrameContext&) = delete;
    RenderFrameContext& operator=(const RenderFrameContext&) = delete;
};
} // namespace azurerender
