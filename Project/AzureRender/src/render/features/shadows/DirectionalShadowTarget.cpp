#include "render/features/shadows/DirectionalShadowTarget.hpp"
#include "render/RenderContext.hpp"
#include <stdexcept>

namespace azurerender {

rhi::RenderPassDesc DirectionalShadowTarget::describe(VkFormat format) {
    constexpr VkPipelineStageFlags tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                           VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkPipelineStageFlags readers = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr VkAccessFlags write = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    rhi::RenderPassDesc desc;
    desc.attachments = {{format, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                         true, true, true}};
    desc.depthAttachment = 0;
    // An atlas lookup may read a different pixel from the next depth write.
    // Both edges are whole-image dependencies, including compute consumers.
    desc.dependencies = {
        {VK_SUBPASS_EXTERNAL, 0, readers | tests, tests, VK_ACCESS_SHADER_READ_BIT | write,
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | write, 0},
        {0, VK_SUBPASS_EXTERNAL, tests, readers, write, VK_ACCESS_SHADER_READ_BIT, 0}};
    return desc;
}

rhi::SamplerDesc DirectionalShadowTarget::samplerDescription() {
    rhi::SamplerDesc desc;
    desc.addressU = desc.addressV = desc.addressW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    desc.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    desc.mipmapLinear = false;
    desc.maxLod = 1.F;
    return desc;
}

DirectionalShadowTarget::DirectionalShadowTarget(rhi::IRhi& backend, rhi::IGpuAllocator& allocator,
                                                 ShadowTargetLayout layout)
    : backend_(backend), allocator_(allocator), layout_(layout) {
    if (!layout.size || layout.format == VK_FORMAT_UNDEFINED || layout.cascades > 4)
        throw std::invalid_argument("Invalid directional shadow target");
    VkImageUsageFlags usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    if (layout.transferSource) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    try {
        image_ = allocator_.createImage2D(layout.size, layout.size, layout.format, usage);
        view_ = backend_.createImageView(image_.image, layout.format, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
        sampler_ = backend_.createSampler(samplerDescription());
        pass_ = backend_.createRenderPass(describe(layout.format));
        framebuffer_ = backend_.createFramebuffer({pass_, {view_}, layout.size, layout.size});
    } catch (...) {
        release();
        throw;
    }
}

DirectionalShadowTarget::~DirectionalShadowTarget() { release(); }

void DirectionalShadowTarget::release() noexcept {
    if (framebuffer_) backend_.destroyFramebuffer(framebuffer_);
    if (pass_) backend_.destroyRenderPass(pass_);
    if (sampler_) backend_.destroySampler(sampler_);
    if (view_) backend_.destroyImageView(view_);
    if (image_.image) allocator_.destroyImage(image_);
}

void DirectionalShadowTarget::bind(RenderContext& context) const noexcept {
    context.shadowFormat = layout_.format;
    context.shadowRenderPass = pass_;
    context.shadowFramebuffer = framebuffer_;
    context.shadowImage = image_.image;
    context.shadowImageView = view_;
    context.shadowSampler = sampler_;
    context.shadowMapSize = layout_.size;
    context.shadowCascadeCount = layout_.cascades;
    context.mainLightShadowFilter = layout_.filter;
}
} // namespace azurerender
