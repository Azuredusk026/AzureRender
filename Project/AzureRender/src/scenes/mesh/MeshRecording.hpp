#pragma once
#include "render/RenderDeviceContext.hpp"
#include "render/RenderFrameContext.hpp"
#include "render/RenderViewContext.hpp"
#include <array>
#include <cstdint>
#include <memory>

namespace azurerender::mesh {

// The frame slot owns attachments and counters until recording finishes.
// A graph callback always receives its recorder from the executor.
struct MeshRecording final {
    MeshRecording(const RenderDeviceContext& device, const RenderViewContext& view,
                  const RenderFrameBindings& frame) noexcept
        : scenePassDescription(view.scenePassDescription), sceneRenderPass(view.sceneRenderPass),
          sceneFramebuffer(frame.sceneFramebuffer), sceneDepthImage(frame.sceneDepthImage),
          sceneDepthView(frame.sceneDepthView), sceneColorImages(frame.sceneColorImages),
          timestampQueryPool(frame.timestampQueryPool), submissionCounters(frame.submissionCounters),
          renderExtent(view.renderExtent), currentFrame(frame.currentFrame), imageIndex(frame.imageIndex),
          shadowMapSize(view.shadowMapSize), shadowCascadeCount(view.shadowCascadeCount),
          rasterizationSamples(view.rasterizationSamples), maxSamplerLodBias(device.descriptorLimits.maxSamplerLodBias),
          displayMaskEnabled(view.displayMaskEnabled), depthTestEnabled(view.depthTestEnabled),
          gpuTimingEnabled(frame.gpuTimingEnabled) {}

    std::shared_ptr<const rhi::RenderPassDesc> scenePassDescription;
    VkRenderPass sceneRenderPass;
    VkFramebuffer sceneFramebuffer;
    VkImage sceneDepthImage;
    VkImageView sceneDepthView;
    std::array<VkImage, 3> sceneColorImages;
    VkQueryPool timestampQueryPool;
    SceneSubmissionCounters* submissionCounters;
    VkExtent2D renderExtent;
    std::uint32_t currentFrame, imageIndex;
    std::uint32_t shadowMapSize, shadowCascadeCount;
    VkSampleCountFlagBits rasterizationSamples;
    float maxSamplerLodBias;
    bool displayMaskEnabled, depthTestEnabled, gpuTimingEnabled;
};

} // namespace azurerender::mesh
