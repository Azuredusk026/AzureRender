#include "render/features/screen_effects/ScreenFeatureContext.hpp"
#include "render/ScreenEffectGpu.hpp"
#include "render/SpatialAntiAliasing.hpp"

namespace azurerender::screen {
namespace {
class FrameHoldFeature final : public IExecutableRenderFeature {
    Scope& scope;
    std::filesystem::path shader;
    std::unique_ptr<ScreenEffectGpu> image;
    FrameHold committed;
    std::optional<FrameHold> pending;
    FrameHoldAction action = FrameHoldAction::Live;
    std::uint64_t lastUse = 0;
    bool initialized = false;

public:
    static constexpr auto id = "frame-hold";
    explicit FrameHoldFeature(Scope& s) : scope(s) {}
    std::string_view name() const noexcept override { return id; }
    RenderPassEvent passEvent(RenderFeatureStage) const noexcept override { return RenderPassEvent::AfterPostProcess; }
    void attach(const RenderContext& context) override {
        shader = std::filesystem::u8path(context.shaderDirectory) / "temporal_copy.frag.spv";
    }
    void prepare(const SceneFrameData&) override {
        const auto& input = scope.input();
        pending = committed;
        action = pending->plan(input.effects.frameHold, input.hold);
        if (action == FrameHoldAction::Live || image) return;
        const auto& config = scope.config;
        image = std::make_unique<ScreenEffectGpu>(*scope.context().rhi, config.passes.output, config.format,
                    config.extent, 1, config.sampler, shader, std::initializer_list<ScreenEffectTexture>{});
    }
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard&) override {
        if (action == FrameHoldAction::Live) return;
        if (action == FrameHoldAction::Capture) pending->captured(scope.input().hold);
        scope.composition.history = {action, image->inputImage(0), initialized,
            [this, upscaling = scope.input().upscaling](rhi::ICommandRecorder& commands) {
                image->record(commands, 0, {});
                if (upscaling) upscaling->pending.replay = true;
            }};
    }
    void onFrameSubmitted(std::uint64_t serial) noexcept override {
        if (!pending) return;
        committed = *pending;
        pending.reset();
        if (action != FrameHoldAction::Live) {
            lastUse = serial;
            initialized = true;
        } else if (image && lastUse <= scope.input().completed) {
            image.reset();
            initialized = false;
        }
    }
    void onFrameAbandoned() noexcept override { pending.reset(); }
    void detach(const RenderContext&) noexcept override {
        image.reset();
        committed.reset();
        pending.reset();
        initialized = false;
    }
};
} // namespace

void registerFrameHold(ExecutableRenderFeatureRegistry& registry, Scope& scope) {
    install<FrameHoldFeature>(registry, scope, {"display"});
}
} // namespace azurerender::screen
