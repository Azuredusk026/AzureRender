#include "render/OffscreenSurface.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/SceneRenderExtent.hpp"

#include <algorithm>

namespace azurerender {

OffscreenSurface::~OffscreenSurface() {
    if (!backend_) return;
    output.reset();
    sampling.reset();
    if (framebuffer_) backend_->destroyFramebuffer(framebuffer_);
    if (shadowFramebuffer_) backend_->destroyFramebuffer(shadowFramebuffer_);
    if (sampler_) backend_->destroySampler(sampler_);
    if (scenePass_) backend_->destroyRenderPass(scenePass_);
    if (shadowPass_) backend_->destroyRenderPass(shadowPass_);
    if (shadowView_) backend_->destroyImageView(shadowView_);
    if (shadow_.image) allocator_->destroyImage(shadow_);
}

void OffscreenSurface::open(RenderContext& context, const RenderViewDescriptor& desc,
                            const RendererProfile& profile, const SceneRendererCapabilities& capabilities) {
    if (backend_) throw std::logic_error("Offscreen surface is already open");
    backend_ = context.rhi;
    allocator_ = context.allocator;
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
    targets = std::make_unique<RenderTargetPool>(*backend_, *allocator_, layout, 1);
    const auto& slot = targets->at(0);
    slot.bind(context);
    const auto shadowSize = std::max(1u, context.shadowMapSize);
    shadow_ = allocator_->createImage2D(shadowSize, shadowSize, context.shadowFormat,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    shadowView_ = backend_->createImageView(shadow_.image, context.shadowFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
    context.shadowImage = shadow_.image;
    context.shadowImageView = shadowView_;

    constexpr auto discard = VK_IMAGE_LAYOUT_UNDEFINED;
    constexpr auto color = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    constexpr auto depth = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    const auto& parent = context.scenePassDescription;
    const bool clearStencil = parent && parent->depthAttachment >= 0 &&
                              parent->attachments.at(parent->depthAttachment).clearStencil;
    rhi::RenderPassDesc pass;
    pass.attachments = {{context.sceneColorFormat, discard, color, true, true, false},
                        {context.depthFormat, discard, depth, true, true, true},
                        {context.normalFormat, discard, color, true, true, false},
                        {VK_FORMAT_R8_UNORM, discard, color, true, true, false}};
    pass.depthAttachment = 1;
    pass.externalReadDependency = true;
    pass.attachments[1].clearStencil = clearStencil;
    scenePass_ = backend_->createRenderPass(pass);
    rhi::RenderPassDesc shadow;
    shadow.attachments = {{context.shadowFormat, discard, depth, true, true, true}};
    shadow.depthAttachment = 0;
    shadow.externalReadDependency = true;
    shadowPass_ = backend_->createRenderPass(shadow);
    framebuffer_ = backend_->createFramebuffer({scenePass_,
        {slot.colorView, slot.depthAttachment(), slot.normalView, slot.maskView}, extent.width, extent.height});
    shadowFramebuffer_ = backend_->createFramebuffer({shadowPass_, {shadowView_}, shadowSize, shadowSize});
    constexpr auto clamp = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_ = backend_->createSampler({VK_FILTER_LINEAR, clamp, clamp, clamp, 0, false});
    context.sceneFramebuffer = framebuffer_;
    context.shadowRenderPass = shadowPass_;
    context.shadowFramebuffer = shadowFramebuffer_;
    context.shadowSampler = sampler_;

    ViewSamplePolicy policy{scenePass_, std::make_shared<const rhi::RenderPassDesc>(pass), desc.msaaSamples,
        clearStencil, desc.multisampleStencil || !clearStencil, desc.reuseMsaaAttachments};
    sampling.prepareTemporal(*targets, context, desc.settings.antiAliasing == 3 && !profile.depthOnly(),
                             capabilities.supportsMotionVectors);
    sampling.prepareRaster(*targets, context, policy, capabilities.supportsMultisampleShading);
    sampling.publish(context, capabilities.supportsMultisampleShading);
    if (!profile.depthOnly()) {
        const auto* temporal = sampling.temporal();
        const std::array<VkImageView, 2> history = temporal
            ? std::array<VkImageView, 2>{temporal->displayMaskView(0), temporal->displayMaskView(1)}
            : std::array<VkImageView, 2>{};
        output = std::make_unique<RenderViewOutput>(context, slot.colorView, sampler_, desc.transfer, slot.maskView, history);
    }
}
} // namespace azurerender
