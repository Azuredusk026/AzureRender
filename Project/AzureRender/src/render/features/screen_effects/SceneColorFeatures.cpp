#include "render/features/screen_effects/ScreenFeatureContext.hpp"
#include "render/features/layered2d/Layered2D.hpp"
#include "render/features/lens/ScreenLens.hpp"

namespace azurerender::screen {
namespace {
class SceneColorFeature : public IExecutableRenderFeature {
protected:
    Scope& scope;
    explicit SceneColorFeature(Scope& s) : scope(s) {}
public:
    RenderPassEvent passEvent(RenderFeatureStage) const noexcept override { return RenderPassEvent::BeforePostProcess; }
    void attach(const RenderContext& context) override {
        if (!context.rhi || !context.renderExtent.width || !context.renderExtent.height)
            throw std::invalid_argument("Scene color requires a device and a nonempty target");
    }
};

class LayersFeature final : public SceneColorFeature {
    std::unique_ptr<Layered2D> layers;
    bool enabled = false;
public:
    static constexpr auto id = "layered-2d";
    explicit LayersFeature(Scope& s) : SceneColorFeature(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData& frame) override {
        const auto& input = scope.input();
        enabled = input.layers && !frame.renderSettings->diagnosticView;
        if (enabled && (!layers || !layers->matches(input.layers))) {
            auto next = std::make_unique<Layered2D>(scope.context(), input.layers, input.layerDirectory);
            scope.retired.replace(layers, std::move(next), input.submitted);
        }
        scope.status.layers = layers.get();
    }
    void declarePasses(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
                       RenderGraphBlackboard&) override {
        if (!enabled) return;
        const auto& input = scope.input();
        static const Layered2DState defaults;
        layers->schedule(graph, resources, context, scope.settings(),
                         input.layerState ? *input.layerState : defaults, input.effectTime);
    }
    void detach(const RenderContext&) noexcept override {
        scope.status.layers = nullptr;
        layers.reset();
    }
};

class LensFeature final : public SceneColorFeature {
    std::unique_ptr<ScreenLens> lens;
    bool enabled = false;
public:
    static constexpr auto id = "lens";
    explicit LensFeature(Scope& s) : SceneColorFeature(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData& frame) override {
        const auto& settings = *frame.renderSettings;
        const auto& input = scope.input();
        enabled = input.lens.active() && !settings.diagnosticView && (!input.layers || !settings.layered.view);
        if (enabled && !lens) lens = std::make_unique<ScreenLens>(scope.context());
    }
    void declarePasses(RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
                       RenderGraphBlackboard& board) override {
        if (!enabled) return;
        const auto& camera = board.require(universal::camera).camera.view;
        const auto& input = scope.input();
        lens->schedule(graph, resources, context, input.lens, input.effectTime, camera.nearPlane, camera.farPlane,
                       camera.projection == CameraProjectionKind::Orthographic, input.layers || input.uniformBlur);
    }
    void detach(const RenderContext&) noexcept override { lens.reset(); }
};
} // namespace

void registerSceneColorFeatures(ExecutableRenderFeatureRegistry& registry, Scope& scope) {
    install<LayersFeature>(registry, scope);
    install<LensFeature>(registry, scope);
}
} // namespace azurerender::screen
