#include "render/RenderTargetPool.hpp"
#include "render/RenderContext.hpp"
#include "render/DepthBarrierAspects.hpp"
#include <utility>

namespace azurerender {

VkFormat RenderTargetPool::depthFormat(const rhi::IRhi& backend, bool stencil) {
    constexpr VkImageUsageFlags usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    for (auto format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT}) {
        if (stencil && !(depthBarrierAspects(format) & VK_IMAGE_ASPECT_STENCIL_BIT)) continue;
        if (backend.imageSampleCounts(format, usage) & VK_SAMPLE_COUNT_1_BIT) return format;
    }
    throw std::runtime_error(stencil ? "No sampled depth-stencil attachment format"
                                     : "No sampled depth attachment format");
}

SceneRasterPass::SceneRasterPass(rhi::IRhi& backend, const RenderTargetLayout& layout, bool clearStencil)
    : backend_(backend) {
    if (clearStencil && (!layout.stencil || !(depthBarrierAspects(layout.depth) & VK_IMAGE_ASPECT_STENCIL_BIT)))
        throw std::invalid_argument("Stencil clear requires a depth-stencil attachment view");
    constexpr auto discard = VK_IMAGE_LAYOUT_UNDEFINED;
    constexpr auto color = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    constexpr auto depth = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    rhi::RenderPassDesc desc;
    desc.attachments = {{layout.color, discard, color, true, true, false},
                        {layout.depth, discard, depth, true, true, true},
                        {layout.normal, discard, color, true, true, false},
                        {VK_FORMAT_R8_UNORM, discard, color, true, true, false}};
    desc.depthAttachment = 1;
    desc.attachments[1].clearStencil = clearStencil;
    constexpr VkPipelineStageFlags output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr VkPipelineStageFlags stages = output | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkPipelineStageFlags readers = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                                          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    constexpr VkAccessFlags writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                     VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    desc.dependencies = {
        {VK_SUBPASS_EXTERNAL, 0, stages | readers, stages, VK_ACCESS_SHADER_READ_BIT | writes,
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | writes, 0},
        {0, VK_SUBPASS_EXTERNAL, stages, output | readers, writes,
         VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0}};
    description_ = std::make_shared<const rhi::RenderPassDesc>(std::move(desc));
    handle_ = backend_.createRenderPass(*description_);
}

SceneRasterPass::~SceneRasterPass() { backend_.destroyRenderPass(handle_); }

bool SceneRasterPass::matches(rhi::IRhi& backend, const RenderTargetLayout& layout, bool clearStencil) const noexcept {
    const auto& attachments = description_->attachments;
    return &backend_ == &backend && attachments[0].format == layout.color && attachments[1].format == layout.depth &&
           attachments[2].format == layout.normal && attachments[1].clearStencil == clearStencil &&
           (!clearStencil || layout.stencil);
}

RenderTargetPool::RasterPass RenderTargetPool::prepareRasterPass(bool clearStencil, RasterPass reuse) {
    if (raster_) throw std::logic_error("Raster targets have already been prepared");
    if (reuse && !reuse->matches(rhi_, layout_, clearStencil))
        throw std::invalid_argument("Incompatible scene render pass");
    if (!reuse) reuse = std::make_shared<SceneRasterPass>(rhi_, layout_, clearStencil);
    try {
        for (auto& slot : slots_) {
            slot.framebuffer = rhi_.createFramebuffer({reuse->handle(),
                {slot.colorView, slot.depthAttachment(), slot.normalView, slot.maskView},
                layout_.extent.width, layout_.extent.height});
        }
    } catch (...) {
        for (auto& slot : slots_)
            if (slot.framebuffer) rhi_.destroyFramebuffer(std::exchange(slot.framebuffer, VK_NULL_HANDLE));
        throw;
    }
    raster_ = std::move(reuse);
    return raster_;
}

void SceneTarget::bind(RenderContext& context) const {
    if (framebuffer) context.sceneFramebuffer = framebuffer;
    context.sceneDepthImage = depth.image;
    context.sceneDepthView = depthView;
    context.sceneDepthAttachmentView = depthAttachment();
    context.sceneColorImages = {color.image, normal.image, mask.image};
    context.sceneColorViews = {colorView, normalView, maskView};
}

RenderTargetPool::RenderTargetPool(rhi::IRhi& rhi, rhi::IGpuAllocator& allocator, RenderTargetLayout layout,
                                   std::size_t slots)
    : rhi_(rhi), allocator_(allocator), layout_(layout), slots_(slots) {
    if (!slots || !layout.extent.width || !layout.extent.height)
        throw std::invalid_argument("Render targets require a nonempty extent and slot list");
    const auto allocate = [&](rhi::GpuImage& image, VkImageView& view, VkFormat format,
                              VkImageAspectFlags aspect, VkImageUsageFlags usage) {
        if (layout.transferSource) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        image = allocator_.createImage2D(layout.extent.width, layout.extent.height, format,
                                         usage | VK_IMAGE_USAGE_SAMPLED_BIT);
        view = rhi_.createImageView(image.image, format, aspect, 1);
    };
    try {
        for (auto& slot : slots_) {
            allocate(slot.color, slot.colorView, layout.color, VK_IMAGE_ASPECT_COLOR_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
            allocate(slot.depth, slot.depthView, layout.depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
            if (layout.stencil)
                slot.stencilView = rhi_.createImageView(slot.depth.image, layout.depth, depthBarrierAspects(layout.depth), 1);
            allocate(slot.normal, slot.normalView, layout.normal, VK_IMAGE_ASPECT_COLOR_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT);
            allocate(slot.mask, slot.maskView, VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        }
    } catch (...) {
        release();
        throw;
    }
}

RenderTargetPool::~RenderTargetPool() { release(); }

void RenderTargetPool::release() noexcept {
    for (auto& slot : slots_) {
        if (slot.framebuffer) rhi_.destroyFramebuffer(slot.framebuffer);
        for (const auto view : {slot.stencilView, slot.depthView, slot.colorView, slot.normalView, slot.maskView})
            if (view) rhi_.destroyImageView(view);
        for (auto* image : {&slot.depth, &slot.color, &slot.normal, &slot.mask})
            if (image->image) allocator_.destroyImage(*image);
    }
}

std::vector<VkImageView> RenderTargetPool::colorViews() const {
    std::vector<VkImageView> result;
    for (const auto& slot : slots_) result.push_back(slot.colorView);
    return result;
}

std::vector<VkImageView> RenderTargetPool::depthViews() const {
    std::vector<VkImageView> result;
    for (const auto& slot : slots_) result.push_back(slot.depthView);
    return result;
}

std::unique_ptr<TemporalReconstruction> RenderTargetPool::temporal(
        const std::string& shaderDirectory, MotionVectorTarget* sharedMotion) const {
    std::vector<TemporalSceneSource> sources;
    sources.reserve(size());
    for (const auto& slot : slots_)
        sources.push_back({slot.color.image, slot.colorView, slot.depth.image, slot.depthView,
                           slot.mask.image, slot.maskView});
    return std::make_unique<TemporalReconstruction>(rhi_, allocator_, layout_.extent, layout_.depth,
                                                     std::move(sources), shaderDirectory, sharedMotion);
}

std::unique_ptr<SceneMultisampling> RenderTargetPool::multisample(const RenderContext& context,
        std::uint32_t count, bool allowStencil, SceneMultisampling::SourcePassLease previous) const {
    if (layout_.stencil && !allowStencil)
        throw std::runtime_error("Material stencil requires the single-sample scene target");
    if (count != 2 && count != 4)
        throw std::runtime_error("Scene multisampling requires two or four samples");
    if (layout_.color != VK_FORMAT_R16G16B16A16_SFLOAT)
        throw std::runtime_error("Multisample resolve requires an RGBA16F scene color target");
    if (!rhi_.supportsSampleShading() || !context.descriptorLimits.standardSampleLocations)
        throw std::runtime_error("Device lacks enabled standard sample shading");
    std::vector<SceneMultisampleDestination> destinations;
    destinations.reserve(size());
    for (const auto& slot : slots_)
        destinations.push_back({{slot.color.image, slot.depth.image, slot.normal.image, slot.mask.image},
                                {slot.colorView, slot.depthAttachment(), slot.normalView, slot.maskView}});
    return std::make_unique<SceneMultisampling>(rhi_, allocator_, layout_.extent, layout_.depth, layout_.normal,
        SceneSecondaryResolve::Average, context.maxFramesInFlight, std::move(destinations), context.shaderDirectory,
        false, count == 2 ? VK_SAMPLE_COUNT_2_BIT : VK_SAMPLE_COUNT_4_BIT, nullptr, std::move(previous));
}
} // namespace azurerender
