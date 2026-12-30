#include "render/OffscreenSurface.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/SceneRenderExtent.hpp"

#include <algorithm>

namespace azurerender {

OffscreenSurface::~OffscreenSurface() {
    if (!backend_) return;
    output.reset();
    sampling.reset();
    if (colorSampler_) backend_->destroySampler(colorSampler_);
}

void OffscreenSurface::open(RenderContext& context, const RenderViewDescriptor& desc,
                            const RendererProfile& profile, const SceneRendererCapabilities& capabilities) {
    if (backend_) throw std::logic_error("Offscreen surface is already open");
    backend_ = context.rhi;
    const auto limit = context.descriptorLimits.maxImageDimension2D;
    const auto extent = resolveSceneRenderExtent(desc.extent.width, desc.extent.height, desc.settings, limit);
    context.swapchainExtent = desc.extent;
    context.renderExtent = {extent.width, extent.height};
    if (!profile.enables("shadows")) {
        // Keep the common frame layout for injected renderers. There is no atlas producer.
        context.shadowMapSize = 1;
        context.shadowCascadeCount = 0;
    }
    if (limit && context.shadowMapSize > limit)
        throw std::invalid_argument("Render view shadow extent exceeds the device image limit");
    const bool stencil = (depthBarrierAspects(context.depthFormat) & VK_IMAGE_ASPECT_STENCIL_BIT) != 0;
    const RenderTargetLayout layout{context.renderExtent, context.sceneColorFormat, context.depthFormat,
                                    context.normalFormat, stencil, true};
    targets = std::make_unique<RenderTargetPool>(*backend_, *context.allocator, layout, 1);
    const ShadowTargetLayout shadow{context.shadowFormat, std::max(1u, context.shadowMapSize),
                                    context.shadowCascadeCount, context.mainLightShadowFilter, true};
    shadow_ = std::make_unique<DirectionalShadowTarget>(*backend_, *context.allocator, shadow);
    shadow_->bind(context);

    const auto& parent = context.scenePassDescription;
    const bool clearStencil = parent && parent->depthAttachment >= 0 &&
                              parent->attachments.at(parent->depthAttachment).clearStencil;
    const auto pass = targets->prepareRasterPass(clearStencil);
    const auto& slot = targets->at(0);
    slot.bind(context);
    ViewSamplePolicy policy{pass->handle(), pass->description(), desc.msaaSamples,
                            clearStencil, desc.multisampleStencil || !clearStencil, desc.reuseMsaaAttachments};
    sampling.prepareTemporal(*targets, context, desc.settings.antiAliasing == 3 && !profile.depthOnly(),
                             capabilities.supportsMotionVectors);
    sampling.prepareRaster(*targets, context, policy, capabilities.supportsMultisampleShading);
    sampling.publish(context, capabilities.supportsMultisampleShading);
    if (!profile.depthOnly()) {
        constexpr auto clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        colorSampler_ = backend_->createSampler({VK_FILTER_LINEAR, clamp, clamp, clamp, 0, false});
        const auto* temporal = sampling.temporal();
        const std::array<VkImageView, 2> history = temporal
            ? std::array<VkImageView, 2>{temporal->displayMaskView(0), temporal->displayMaskView(1)}
            : std::array<VkImageView, 2>{};
        output = std::make_unique<RenderViewOutput>(context, slot.colorView, colorSampler_, desc.transfer, slot.maskView, history);
    }
}
} // namespace azurerender
