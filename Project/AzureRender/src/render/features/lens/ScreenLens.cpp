#include "render/features/lens/ScreenLens.hpp"
#include "render/features/FeatureColorPass.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace azurerender {
namespace {
constexpr auto fragment = VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr auto sampler = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto depthRead = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

struct LensPush {
    float rain{}, ripple{}, seconds{}, radius{};
    float focus{}, range{}, nearPlane{}, farPlane{};
    std::uint32_t planar{}, orthographic{};
};
static_assert(sizeof(LensPush) == 40);

struct Stage {
    const char* name;
    LensPush push;
};

bool within(float value, float maximum) {
    return value >= 0 && value <= maximum;
}
} // namespace

struct ScreenLens::Impl {
    using Targets = std::vector<std::unique_ptr<FeatureTexture>>;
    rhi::IRhi& backend;
    VkExtent2D extent;
    VkFormat format;
    std::shared_ptr<Targets> targets;
    FeatureSampler linear, nearest;
    FeatureBindings bindings;
    FeatureColorPass pass;

    explicit Impl(const RenderContext& context)
        : backend(*context.rhi), extent(context.renderExtent), format(context.sceneColorFormat),
          targets(std::make_shared<Targets>(context.maxFramesInFlight)),
          linear(backend, VK_FILTER_LINEAR), nearest(backend, VK_FILTER_NEAREST),
          bindings(backend, {{0, sampler, 1, fragment}, {1, sampler, 1, fragment}},
                   2 * context.maxFramesInFlight, {fragment, sizeof(LensPush)}),
          pass(context, "fullscreen_triangle.vert", "screen_lens.frag", bindings.layout(), false) {
        FeatureTextureBatch batch(backend);
        for (auto& image : *targets)
            batch.add(image, VK_IMAGE_VIEW_TYPE_2D, {extent.width, extent.height, 1}, format, 1, 1,
                      {textureUse::copyDestination, textureUse::colorLoad | textureUse::colorWrite | textureUse::fragmentRead});
        batch.commit();
        // FeatureColorPass 会加载附件。首次混合前给每张临时图定义有限的底色。
        backend.executeOwnedOneShot(targets, [&](auto& commands) {
            for (const auto& image : *targets)
                commands.clearColorImage(image->image(), VK_IMAGE_LAYOUT_GENERAL, VkClearColorValue{});
        });
    }

    void draw(RenderGraph& graph, const SceneGraphResources& scene, unsigned set, const Stage& stage,
              RenderGraph::ResourceId source, RenderGraph::ResourceId destination) {
        const bool depth = stage.push.radius > 0 && !stage.push.planar;
        bindings.screen(set, 0, graph, source, linear, sampled);
        // 同一管线的两个描述符始终有效。无需深度的分支只引用本次源图。
        bindings.screen(set, 1, graph, depth ? scene.depth : source, nearest, depth ? depthRead : sampled);
        SceneGraphResources output{};
        output.color = destination;
        const auto id = pass.schedule(graph, output, extent, stage.name, bindings.set(set), stage.push);
        graph.use(id, source, RenderGraphUsage::Sampled, false);
        if (depth) graph.use(id, scene.depth, RenderGraphUsage::Sampled, false);
    }
};

ScreenLens::ScreenLens(const RenderContext& context) {
    if (!context.rhi || !context.renderExtent.width || !context.renderExtent.height ||
        !context.maxFramesInFlight || context.maxFramesInFlight > std::numeric_limits<unsigned>::max() / 4 ||
        context.sceneColorFormat == VK_FORMAT_UNDEFINED)
        throw std::invalid_argument("Incomplete screen lens context");
    if (!context.rhi->supportsSampledImage(context.sceneColorFormat, true) ||
        !context.rhi->supportsStorageImage(context.sceneColorFormat))
        throw std::runtime_error("Screen lens requires a filterable HDR feature texture");
    impl_ = std::make_unique<Impl>(context);
}

ScreenLens::~ScreenLens() = default;

void ScreenLens::schedule(RenderGraph& graph, const SceneGraphResources& scene, const RenderContext& context,
                          const ScreenLensSettings& settings, float seconds, float nearPlane, float farPlane,
                          bool orthographic, bool flat) {
    if (!within(settings.rain, 1) || !within(settings.ripple, 1) || !within(settings.radius, 12))
        throw std::invalid_argument("Invalid screen lens intensity or radius");
    if (!settings.active()) return;
    auto& lens = *impl_;
    const auto frame = context.currentFrame;
    if (context.rhi != &lens.backend || context.sceneColorFormat != lens.format ||
        context.renderExtent.width != lens.extent.width || context.renderExtent.height != lens.extent.height ||
        context.maxFramesInFlight != lens.targets->size() || frame >= context.maxFramesInFlight ||
        scene.color >= graph.resources().size() || !graph.imageView(scene.color))
        throw std::invalid_argument("Invalid screen lens frame or scene color");

    const auto& target = *lens.targets->at(frame);
    if (graph.image(scene.color) == target.image() || graph.imageView(scene.color) == target.view())
        throw std::invalid_argument("Screen lens source aliases its intermediate target");
    const bool wet = settings.rain > 0 || settings.ripple > 0;
    const bool blur = settings.radius > 0;
    if (wet && !std::isfinite(seconds)) throw std::invalid_argument("Invalid screen lens time");
    if (blur && !flat) {
        if (!std::isfinite(settings.focus) || settings.focus < .01F ||
            !std::isfinite(settings.range) || settings.range < .01F ||
            !(nearPlane > 0 && farPlane > nearPlane) || !std::isfinite(farPlane))
            throw std::invalid_argument("Invalid screen lens focus or camera planes");
        if (scene.depth >= graph.resources().size() || !graph.imageView(scene.depth) ||
            !(graph.resources()[scene.depth].initial.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) ||
            graph.image(scene.depth) == graph.image(scene.color) || graph.image(scene.depth) == target.image() ||
            graph.imageView(scene.depth) == graph.imageView(scene.color) || graph.imageView(scene.depth) == target.view())
            throw std::invalid_argument("Screen lens defocus requires a separate sampled scene depth");
    }

    const Stage weather{"lens-weather", {settings.rain, settings.ripple, seconds}};
    const Stage defocus{"lens-defocus", {0, 0, 0, settings.radius, settings.focus, settings.range,
                                        nearPlane, farPlane, flat, orthographic}};
    const Stage resolve{"lens-resolve", {}};
    const auto& first = !blur || (wet && settings.weatherFirst) ? weather : defocus;
    const auto& second = wet && blur ? (settings.weatherFirst ? defocus : weather) : resolve;
    const auto temporary = target.import(graph, "lens-intermediate").resource;
    lens.draw(graph, scene, 2 * frame, first, scene.color, temporary);
    lens.draw(graph, scene, 2 * frame + 1, second, temporary, scene.color);
}
} // namespace azurerender
