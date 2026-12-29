#include "render/features/screen_effects/ScreenFeatureContext.hpp"
#include "render/ScreenBlackoutGpu.hpp"
#include "render/ScreenEffectGpu.hpp"

#include <cmath>
#include <cstring>

namespace azurerender::screen {
namespace {
using Commands = rhi::ICommandRecorder;
using Parameters = std::array<float, 12>;
using Mode = ScreenEffectGpu::InputMode;

class ScreenEffect : public IExecutableRenderFeature {
protected:
    Scope& scope;
    std::filesystem::path directory;
    explicit ScreenEffect(Scope& s) : scope(s) {}
    const ScreenEffectInputs& effects() const { return scope.input().effects; }
public:
    RenderPassEvent passEvent(RenderFeatureStage) const noexcept override { return RenderPassEvent::AfterPostProcess; }
    void attach(const RenderContext& context) override {
        directory = std::filesystem::u8path(context.shaderDirectory);
        if (!scope.config.passes.output || !scope.config.sampler)
            throw std::invalid_argument("Screen effects require a display pass and sampler");
    }
};

class TexturedEffect : public ScreenEffect {
protected:
    using ScreenEffect::ScreenEffect;
    std::unique_ptr<ScreenEffectGpu> gpu;
    void ensure(const char* shader, std::initializer_list<ScreenEffectTexture> textures,
                Mode mode = Mode::CaptureDisplay) {
        if (gpu && gpu->matches(textures)) return;
        const auto& ctx = scope.context();
        const auto& cfg = scope.config;
        auto next = std::make_unique<ScreenEffectGpu>(*ctx.rhi, cfg.passes.output, cfg.format, cfg.extent,
                    ctx.maxFramesInFlight, cfg.sampler, directory / shader, textures, mode);
        scope.retired.replace(gpu, std::move(next), scope.input().submitted);
    }
    ScreenDraw draw(Parameters values) const {
        return [effect = gpu.get(), slot = scope.context().currentFrame, values](Commands& commands) {
            effect->record(commands, slot, values);
        };
    }
    void filter(const char* name, Parameters values) {
        scope.composition.filters.push_back({name, gpu->inputImage(scope.context().currentFrame), draw(values)});
    }
public:
    void detach(const RenderContext&) noexcept override { gpu.reset(); }
};

class ChromaticFeature final : public TexturedEffect {
public:
    static constexpr auto id = "screen-chromatic";
    explicit ChromaticFeature(Scope& s) : TexturedEffect(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData&) override {
        if (const auto& x = effects().chromatic)
            ensure("opening_chromatic.frag.spv", {{x->noise, {256, 256}, VK_FILTER_LINEAR},
                                                   {x->timeline, {64, 1}, VK_FILTER_LINEAR}});
    }
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override {
        const auto size = scope.config.extent;
        if (const auto& x = effects().chromatic)
            filter("chromatic", {scope.seconds(), x->ratio, x->unstable, x->filamentScale, x->rage,
                    static_cast<float>(size.width), static_cast<float>(size.height), scope.encodeSrgb() ? 1.F : 0.F});
    }
};

class MoveFeature final : public TexturedEffect {
public:
    static constexpr auto id = "screen-move";
    explicit MoveFeature(Scope& s) : TexturedEffect(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData&) override {
        if (const auto& x = effects().move)
            ensure("opening_screen_move.frag.spv", {{x->bands, {1, 32}, VK_FILTER_NEAREST, VK_FORMAT_R8G8B8A8_UNORM},
                {x->instability, {64, 1}, VK_FILTER_LINEAR},
                {x->flow, {32, 18}, VK_FILTER_NEAREST, VK_FORMAT_R8G8B8A8_SRGB, true},
                {x->timeline, {32, 1}, VK_FILTER_NEAREST}});
    }
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override {
        const auto size = scope.config.extent;
        if (const auto& x = effects().move)
            filter("movement", {scope.seconds(), x->ratio, x->speed, x->unstable, static_cast<float>(size.width),
                    static_cast<float>(size.height), scope.config.sampling.integerTexels() ? 1.F : 0.F});
    }
};

class GlitchFeature final : public TexturedEffect {
public:
    static constexpr auto id = "screen-glitch";
    explicit GlitchFeature(Scope& s) : TexturedEffect(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData&) override {
        if (const auto& x = effects().glitch; x && x->ratio > 0)
            ensure("opening_glitch.frag.spv", {{x->timeline, {64, 1}, VK_FILTER_LINEAR}}, Mode::ExternalBlend);
    }
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext& ctx,
                       RenderGraphBlackboard& board) override {
        const auto* sample = board.find(secondaryColor);
        const auto& x = effects().glitch;
        if (!sample || !x || x->ratio <= 0) return;
        gpu->bindInput(ctx.currentFrame, sample->view);
        const auto& cfg = scope.config;
        Parameters values{scope.seconds(), x->ratio, x->length, x->dotScale, x->speed, x->unstable};
        if (cfg.sampling.preparePhaseOnCpu()) {
            const float step = std::floor(scope.seconds() * x->speed);
            values[6] = step * 12.9898F + step * 78.233002F;
            values[7] = 1.F;
        }
        const std::array<std::uint32_t, 4> sampling{cfg.extent.width, cfg.extent.height, 0,
                                                    cfg.sampling.integerTexels() ? 1u : 0u};
        std::memcpy(values.data() + 8, sampling.data(), sizeof(sampling));
        scope.composition.overlays.push_back({draw(values), {sample->resource}});
    }
};

class BlackoutFeature final : public ScreenEffect {
    std::unique_ptr<ScreenBlackoutGpu> gpu;
public:
    static constexpr auto id = "screen-blackout";
    explicit BlackoutFeature(Scope& s) : ScreenEffect(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData&) override {
        const auto& x = effects().blackout;
        if (!x || (gpu && gpu->matches(x->ramp, x->timeline))) return;
        const auto& ctx = scope.context();
        auto next = std::make_unique<ScreenBlackoutGpu>(*ctx.rhi, scope.config.passes.output, ctx.maxFramesInFlight,
                    directory, x->ramp, x->timeline, scope.config.sampling.integerTexels());
        scope.retired.replace(gpu, std::move(next), scope.input().submitted);
    }
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext& ctx,
                       RenderGraphBlackboard& board) override {
        const auto* sample = board.find(opaqueColor);
        const auto& x = effects().blackout;
        if (!x || !sample) return;
        gpu->bindOpaqueColor(ctx.currentFrame, sample->view, scope.config.sampler);
        const ScreenBlackoutParameters params{x->ratio, x->blind, x->unstable, x->length,
                                              x->dotScale, x->speed, x->blindTop, x->blindBottom};
        scope.composition.overlays.push_back({
            [fx = gpu.get(), slot = ctx.currentFrame, size = scope.config.extent,
             time = scope.seconds(), params](Commands& commands) { fx->record(commands, slot, size, time, params); },
            {sample->resource}});
    }
    void detach(const RenderContext&) noexcept override { gpu.reset(); }
};

class NoiseFeature final : public ScreenEffect {
    float opacity = 0;
public:
    static constexpr auto id = "screen-noise";
    explicit NoiseFeature(Scope& s) : ScreenEffect(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData&) override { opacity = effects().noiseOpacity; }
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override {
        if (opacity <= 0) return;
        scope.composition.overlays.push_back({
            [fx = scope.display, size = scope.config.extent, time = scope.seconds(), value = opacity](Commands& commands) {
                fx->recordNoise(commands, value, time, size);
            }, {}});
    }
    void detach(const RenderContext&) noexcept override { opacity = 0; }
};

class SignalFeature final : public TexturedEffect {
public:
    static constexpr auto id = "screen-signal";
    explicit SignalFeature(Scope& s) : TexturedEffect(s) {}
    std::string_view name() const noexcept override { return id; }
    void prepare(const SceneFrameData&) override {
        if (const auto& x = effects().signal)
            ensure("signal_noise.frag.spv", {{x->ramp, {32, 32}, VK_FILTER_NEAREST},
                {x->ramp2, {32, 32}, VK_FILTER_NEAREST},
                {x->flow, {32, 18}, VK_FILTER_NEAREST, VK_FORMAT_R8G8B8A8_SRGB, true},
                {x->timeline, {64, 1}, VK_FILTER_LINEAR}}, Mode::AdditiveTextures);
    }
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override {
        if (const auto& x = effects().signal) scope.composition.overlays.push_back({draw(x->values), {}});
    }
};
} // namespace

void registerEffectFeatures(ExecutableRenderFeatureRegistry& registry, Scope& scope) {
    install<ChromaticFeature>(registry, scope, {"display"});
    install<MoveFeature>(registry, scope, {"display"});
    install<GlitchFeature>(registry, scope, {"display"});
    install<BlackoutFeature>(registry, scope, {"display"});
    install<NoiseFeature>(registry, scope, {"display"});
    install<SignalFeature>(registry, scope, {"display"});
}
} // namespace azurerender::screen
