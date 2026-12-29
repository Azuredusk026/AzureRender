#include "SceneLinearPass.hpp"
#include "render/FullscreenTriangle.hpp"
#include "render/RenderSettings.hpp"
#include <array>
#include <cmath>
#include <filesystem>
#include <stdexcept>

namespace azurerender {
namespace {
using Transfer = std::array<float, 32>;
static_assert(sizeof(Transfer) == 128);

Transfer parameters(const RenderSettings& settings, const DisplayPipelines::Grade& options) {
    const auto& b = settings.bloom;
    const auto& g = settings.grade;
    const auto n = options.bloomLevels;
    if (n > 6U || options.bloomSpread > 255U)
        throw std::invalid_argument("Invalid scene bloom inputs");
    const float strength = b.enabled && options.bloom == DisplayPipelines::Bloom::Scene ? b.strength : 0.F;
    // Exactly representable integer. Low 3 bits select the bloom levels,
    // 3..4 the display curve, 5 the LUT domain and 6..13 the blend.
    const auto tone = !g.toneMappingEnabled ? 0U : g.toneCurve == ToneCurve::Neutral ? 2U : 1U;
    const auto mix = g.lut.asset.empty() ? 0U : static_cast<unsigned>(std::lround(g.lutContribution * 255.F));
    const auto flags = n | (tone << 3U) | (static_cast<unsigned>(options.lutDomain) << 5U) | (mix << 6U);
    const float spread = b.scatter.value_or(options.bloomSpread / 255.F);
    return {
        g.sceneTint[0], g.sceneTint[1], g.sceneTint[2], g.vibrance,
        g.contrast, g.exposureEv, g.saturation, options.displayMask,
        g.lift[0], g.lift[1], g.lift[2], g.vignetteStrength,
        g.gamma[0], g.gamma[1], g.gamma[2], g.vignetteInner,
        g.tint[0], g.tint[1], g.tint[2], g.vignetteOuter,
        g.lensDispersion[0], g.lensDispersion[1], g.sourceJitterPixels[0], g.sourceJitterPixels[1],
        g.whiteBalance[0], g.whiteBalance[1], b.threshold, b.softKnee,
        strength, float(flags), n ? bloomLevelSpread(spread, n, options.wideBloom) : 0.F, g.lut.exposureMultiplier};
}
} // namespace

SceneLinearPass::SceneLinearPass(const RenderContext& ctx, VkPipelineLayout layout)
    : device_(*ctx.rhi), extent_(ctx.renderExtent), layout_(layout), targets_(ctx.maxFramesInFlight) {
    if (!layout_ || !extent_.width || !extent_.height || targets_.empty())
        throw std::invalid_argument("Scene grading requires a display layout, extent and frame slots");
    try {
        constexpr auto format = VK_FORMAT_R16G16B16A16_SFLOAT;
        rhi::RenderPassDesc pass;
        pass.attachments = {{format, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                             false, true, false}};
        pass.externalReadDependency = true;
        pass_ = device_.createRenderPass(pass);
        const FullscreenTriangle triangle(device_, std::filesystem::u8path(ctx.shaderDirectory));
        pipeline_ = triangle.create("scene_linear.frag.spv", triangle.target(layout_, pass_));
        for (auto& target : targets_) {
            target.image = device_.allocator().createImage2D(extent_.width, extent_.height, format,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
            target.view = device_.createImageView(target.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
            target.framebuffer = device_.createFramebuffer({pass_, {target.view}, extent_.width, extent_.height});
        }
    } catch (...) {
        release();
        throw;
    }
}

SceneLinearPass::~SceneLinearPass() { release(); }

void SceneLinearPass::release() noexcept {
    for (auto& target : targets_) {
        if (target.framebuffer) device_.destroyFramebuffer(target.framebuffer);
        if (target.view) device_.destroyImageView(target.view);
        if (target.image.image) device_.allocator().destroyImage(target.image);
    }
    if (pipeline_) device_.destroyPipeline(pipeline_);
    if (pass_) device_.destroyRenderPass(pass_);
}

RenderGraph::ResourceId SceneLinearPass::schedule(RenderGraph& graph, unsigned slot, VkDescriptorSet images,
        const RenderSettings& settings, const DisplayPipelines::Grade& grade, RenderGraph::ResourceId input,
        RenderGraph::ResourceId mask, const BloomPyramid::Inputs* bloom) const {
    const auto& target = targets_.at(slot);
    rhi::ImageBarrierDesc image{};
    image.image = target.image.image;
    image.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    const auto output = graph.importImage("scene-graded-hdr", image);
    const auto constants = parameters(settings, grade);
    const auto pass = graph.addCommandPass("scene-linear-grade",
        [this, framebuffer = target.framebuffer, constants, images](rhi::ICommandRecorder& commands) {
            commands.beginFullExtentPass({pass_, framebuffer, extent_, {}});
            commands.bindPipeline(pipeline_);
            commands.bindDescriptorSet(layout_, images);
            commands.pushConstants(layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, constants.data(), sizeof(constants));
            commands.draw(3);
            commands.endRenderPass();
        });
    graph.use(pass, input, RenderGraphUsage::Sampled, false);
    graph.use(pass, mask, RenderGraphUsage::Sampled, false);
    if (bloom) bloom->sample(graph, pass);
    graph.attachment(pass, output, RenderGraphUsage::ColorAttachment, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return output;
}
} // namespace azurerender
