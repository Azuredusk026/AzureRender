#include "render/ViewRenderer.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/RenderViewOutput.hpp"
#include "render/UniversalFrameData.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"

namespace azurerender {
namespace {
SceneGraphResources importTargets(RenderGraph& graph, const ViewFrameInput& input) {
    const auto& context = input.context;
    const auto& slot = input.targets.at(context.imageIndex);
    const auto image = [&](unsigned index, const char* label, VkImage handle, VkImageView view,
                           VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT) {
        rhi::ImageBarrierDesc initial{};
        initial.image = handle;
        initial.aspectMask = aspect;
        return graph.importImage(!input.cameraSlot ? std::string(label) : input.label() + "-" + std::to_string(index),
                                 initial, view);
    };
    SceneGraphResources resources{
        image(0, "scene-color", slot.color.image, slot.colorView),
        image(1, "scene-depth", slot.depth.image, slot.depthView, depthBarrierAspects(context.depthFormat)),
        image(2, "scene-normal", slot.normal.image, slot.normalView),
        image(3, "shadow-map", context.shadowImage, context.shadowImageView, depthBarrierAspects(context.shadowFormat))};
    resources.displayMask = image(4, "display-mask", slot.mask.image, slot.maskView);
    return resources;
}
} // namespace

ViewRenderer::ViewRenderer() : profile_(RendererProfile::named("standard-3d")) {}
ViewRenderer::ViewRenderer(RendererProfile profile) { configure(std::move(profile)); }

ViewRenderer::~ViewRenderer() = default;
ViewRenderer::ViewRenderer(ViewRenderer&&) noexcept = default;
ViewRenderer& ViewRenderer::operator=(ViewRenderer&&) noexcept = default;

void ViewRenderer::openScreen(const RenderContext& context, const RenderTargetPool& targets,
                              const ScreenConfiguration& config) {
    if (screen_ && screen_->pending()) throw std::logic_error("Cannot replace an active screen generation");
    screen_ = std::make_unique<ScreenFeatures>(context, targets, config, profile_);
}

void ViewRenderer::closeScreen() noexcept { screen_.reset(); }

const ScreenStatus& ViewRenderer::screenStatus() const noexcept {
    static const ScreenStatus empty{};
    return screen_ ? screen_->status() : empty;
}

void ViewRenderer::prepareFrame(const ViewFrameInput& input) {
    if (!input.screen) return;
    if (!screen_) throw std::logic_error("No screen generation attached to this view");
    if (automatic_) {
        const auto id = input.scene ? input.scene->name() : std::string_view{};
        const auto& selected = RendererProfile::select(id, input.screen->layers != nullptr);
        if (selected.id != profile_.id) {
            RendererProfile next = selected;
            screen_->prepare(next, input);
            profile_ = std::move(next);
            return;
        }
    }
    screen_->prepare(profile_, input);
}

void ViewRenderer::submitted(const ViewFrameInput& input, std::uint64_t serial) noexcept {
    if (input.screen && screen_) screen_->submitted(serial);
    if (input.scene) input.scene->onFrameSubmitted(serial);
    if (input.temporal) input.temporal->commit(serial);
}

void ViewRenderer::abandoned(const ViewFrameInput& input) noexcept {
    if (input.screen && screen_) screen_->abandoned();
    if (input.scene) input.scene->onFrameAbandoned();
    if (input.temporal) input.temporal->cancel();
}

void ViewRenderer::configure(RendererProfile profile) {
    if (screen_ && screen_->pending()) throw std::logic_error("Cannot change an active screen profile");
    profile.validate();
    profile_ = std::move(profile);
    automatic_ = false;
}

RenderedView ViewRenderer::renderFrame(const ViewFrameInput& input, RenderGraph& graph) {
    if (input.screen && input.offscreen) throw std::invalid_argument("A view has one output destination");
    auto& context = input.context;
    const auto slot = context.currentFrame;
    const auto index = context.imageIndex;
    const std::string prefix = input.label();
    if (input.multisampling) context.sceneFramebuffer = input.multisampling->framebuffer(slot);
    else input.targets.at(index).bind(context);
    RenderedView result{importTargets(graph, input)};
    auto& resolved = result.resources;
    if (input.shadowHistory) graph.offerDepthHistory(resolved.shadow, *input.shadowHistory);

    auto* temporal = input.temporal;
    std::array<RenderGraph::ResourceId, 2> motion{};
    if (temporal && input.scene && input.scene->capabilities().supportsMotionVectors && !profile_.depthOnly()) {
        motion = temporal->importMotion(graph, prefix);
        resolved.motion = motion[0];
        resolved.motionSurfaceDepth = motion[1];
        const auto* state = input.scene->sceneState();
        if (state && state->temporalFrame) {
            temporal->prepare(*state->temporalFrame, slot, index);
            result.temporal = true;
        } else temporal->cancel();
    }

    auto source = resolved;
    std::array<RenderGraph::ResourceId, 3> samples{};
    if (auto* msaa = input.multisampling) {
        const auto label = input.cameraSlot ? "view-samples-" + std::to_string(*input.cameraSlot) : "main-samples";
        samples = msaa->importSources(graph, slot, label);
        source.color = samples[0];
        source.depth = samples[1];
        source.normal = samples[2];
        source.displayMask = msaa->importDisplayMaskSource(graph, slot, label);
    }
    RenderGraphBlackboard board;
    board.publish(kRendererProfile, profile_);
    UniversalFrameData data;
    data.update(input.frame);
    data.publish(context.viewContext(), context.frameContext(board), source);
    if (input.scene) input.scene->registerViewPasses(graph, source, context, board);
    if (auto* msaa = input.multisampling)
        msaa->schedule(graph, slot, index, samples, {resolved.color, resolved.depth, resolved.normal},
                       input.cameraSlot ? "view-multisample-" + std::to_string(*input.cameraSlot) : "main-multisample-resolve",
                       std::array<RenderGraph::ResourceId, 2>{source.displayMask, resolved.displayMask});

    result.displayMask = resolved.displayMask;
    if (result.temporal) {
        if (const auto history = temporal->schedule(graph, resolved.color, resolved.depth, motion, prefix, resolved.displayMask)) {
            result.displayMask = *history;
            result.displayHistory = 1U + temporal->preparedDisplayMaskIndex();
        }
    }
    if (input.screen && !screen_) throw std::logic_error("Screen target closed before declaration");
    board.publish(universal::resolved, resolved);
    result.scenePassCount = input.screen ? screen_->declare(graph, input, result, board) : graph.passes().size();
    if (profile_.depthOnly()) {
        result.output = resolved.depth;
        const auto ready = graph.addPass(prefix + "-depth-ready");
        graph.use(ready, resolved.depth, RenderGraphUsage::Sampled, false);
    } else if (input.offscreen) {
        result.output = input.offscreen->schedule(graph, resolved.color, prefix, result.temporal,
                                                  result.displayMask, result.displayHistory);
    }
    return result;
}
} // namespace azurerender
