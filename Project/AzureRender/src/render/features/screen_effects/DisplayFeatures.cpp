#include "render/features/screen_effects/ScreenFeatureContext.hpp"

#include "render/features/color_grading/SceneLinearPass.hpp"
#include "render/SpatialAntiAliasing.hpp"
#include "render/features/screen_effects/DisplayBindings.hpp"
#include "render/reload/RenderReloadService.hpp"

namespace azurerender::screen {
namespace {

class DisplayFeature final : public IExecutableRenderFeature {
    Scope& scope;
    struct Generation {
        std::string directory;
        std::shared_ptr<const void> lease;
        DisplayPipelines pipelines;
        std::unique_ptr<SceneLinearPass> sceneGrade;

        Generation(rhi::IRhi& rhi, const std::filesystem::path& path, DisplayPipelines::Targets targets)
            : directory(path.u8string()), pipelines(rhi, path, targets) {}
        void ensureSceneGrade(const RenderContext& input) {
            if (sceneGrade) return;
            auto context = input;
            context.shaderDirectory = directory;
            sceneGrade = std::make_unique<SceneLinearPass>(context, pipelines.layout());
        }
    };
    std::unique_ptr<Generation> active;
    std::unique_ptr<RenderReloadService> reload;
    VkDescriptorSetLayout layout{};
    std::unique_ptr<DisplayBindings> bindings;
    bool useSceneGrade = false;

    class Replacement final : public StagedRenderReload {
        DisplayFeature& target;
        std::unique_ptr<Generation> next;
    public:
        Replacement(DisplayFeature& target, std::unique_ptr<Generation> incoming)
            : target(target), next(std::move(incoming)) {}
        bool prepare() override {
            if (target.active->sceneGrade) next->ensureSceneGrade(target.scope.context());
            return true;
        }
        void publish() override {
            auto& screen = target.scope;
            screen.retired.replace(target.active, std::move(next), screen.input().submitted);
            screen.display = &target.active->pipelines;
        }
    };

public:
    static constexpr auto id = "display";
    explicit DisplayFeature(Scope& s) : scope(s) {}
    std::string_view name() const noexcept override { return id; }
    void attach(const RenderContext& context) override {
        const auto& passes = scope.config.passes;
        layout = DisplayBindings::createLayout(*context.rhi);
        const DisplayPipelines::Targets targets{layout, passes.grade, passes.output, passes.showcase,
                                                 scope.config.bloom.levels > 0};
        const auto directory = std::filesystem::u8path(context.shaderDirectory);
        active = std::make_unique<Generation>(*context.rhi, directory, targets);
        bindings = std::make_unique<DisplayBindings>(*context.rhi, layout, context.maxFramesInFlight);
        scope.display = &active->pipelines;
        auto options = RenderReloadSettings::development(directory);
        if (options.enabled()) {
            options.outputs = {"hud.vert.spv", "hud.frag.spv", "fullscreen_triangle.vert.spv",
                targets.showcase ? "inner_outline_showcase.frag.spv" : "inner_outline.frag.spv",
                "scene_linear.frag.spv", "monochrome_screen_noise.frag.spv"};
            reload = std::make_unique<RenderReloadService>(std::move(options),
                [this, backend = context.rhi, targets](const RenderReloadBatch& batch) {
                    auto next = std::make_unique<Generation>(*backend, batch.directory, targets);
                    next->lease = batch.directoryLease;
                    return std::make_unique<Replacement>(*this, std::move(next));
                });
            scope.status.displayReload = reload.get();
        }
    }
    void detach(const RenderContext& context) noexcept override {
        scope.display = nullptr;
        scope.status.displayReload = nullptr;
        reload.reset();
        bindings.reset();
        active.reset();
        if (layout) context.rhi->destroyDescriptorSetLayout(layout);
        layout = VK_NULL_HANDLE;
    }
    void prepare(const SceneFrameData& frame) override {
        if (reload) reload->poll();
        const auto& ctx = scope.context();
        const auto& input = scope.input();
        const auto index = ctx.imageIndex;
        const auto& settings = *frame.renderSettings;
        useSceneGrade = settings.grade.sceneLinear && !settings.diagnosticView &&
                 input.bloom != DisplayPipelines::Bloom::Isolated;
        if (useSceneGrade) active->ensureSceneGrade(ctx);
        bindings->prepare(ctx.currentFrame, {scope.targets.at(index), scope.config.sampler, ctx.shadowImageView,
                          ctx.shadowSampler, scope.view->temporal, scope.bloomView, scope.bloomSampler,
                          useSceneGrade ? active->sceneGrade->view(ctx.currentFrame) : VK_NULL_HANDLE},
                          input.grid, settings.grade.lut);
        scope.status.lutDimension = bindings->lut().dimension();
        scope.status.lutDomain = bindings->lut().inputDomain();
        scope.hud = [this, buffer = input.hudBuffer, offset = input.hudOffset, count = input.hudCount,
                     ui = input.output.hud](rhi::ICommandRecorder& commands) {
            if (count) active->pipelines.recordHud(commands, buffer, offset, count);
            if (ui) ui(commands);
        };
    }
    void declarePasses(RenderGraph& graph, const SceneGraphResources&, const RenderContext& context,
                       RenderGraphBlackboard& board) override {
        const auto& scene = board.require(universal::resolved);
        const auto& resolved = board.require(resolvedDisplay);
        const auto& input = scope.input();
        const auto& settings = scope.settings();
        const auto* bloom = board.find(bloomInputs);
        const auto& lut = bindings->lut();
        DisplayPipelines::Grade grade{lut.dimension(), lut.inputDomain(),
            scope.config.passes.showcase ? 0.F : 1.F + resolved.history, scope.encodeSrgb()};
        grade.bloom = input.bloom;
        grade.bloomLevels = bloom ? bloom->count : 0;
        grade.bloomSpread = scope.status.bloom.spread;
        grade.wideBloom = scope.status.bloom.wide;
        auto color = scene.color;
        if (useSceneGrade) {
            color = active->sceneGrade->schedule(graph, context.currentFrame, bindings->descriptor(context.currentFrame, true),
                                         settings, grade, color, resolved.mask, bloom);
            grade.sceneGraded = true;
            grade.bloom = DisplayPipelines::Bloom::Disabled;
            grade.bloomLevels = 0;
        }
        const auto descriptor = bindings->descriptor(context.currentFrame, grade.bloomLevels != 0);
        auto& layer = scope.composition.display;
        layer.draw = [this, grade, descriptor, &settings](rhi::ICommandRecorder& commands) {
            active->pipelines.recordGrade(commands, descriptor, settings, grade);
        };
        if (bloom && !useSceneGrade) layer.samples.assign(bloom->images.begin(), bloom->images.begin() + bloom->count);
        for (auto sample : {color, scene.depth, scene.normal, resolved.mask, scene.shadow})
            layer.samples.push_back(sample);

        auto* spatial = input.spatial;
        const bool diagnostic = settings.diagnosticView != 0;
        const int mode = spatial ? spatialAntiAliasingMode(settings.antiAliasing, resolved.temporal,
                                         resolved.multisample, settings.msaaEdgeFilter) : 0;
        auto* trace = input.upscaling ? input.upscaling->begin(context.renderExtent, scope.config.extent,
                       settings.scalePercent, mode, spatial != nullptr, diagnostic) : nullptr;
        if (!spatial) return;
        rhi::ImageBarrierDesc image{};
        image.image = spatial->inputImage().image;
        image.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        const auto linear = graph.importImage("linear-display", image);
        const auto pass = graph.addCommandPass("post-process-grade",
            [spatial, size = context.renderExtent, draw = layer.draw](rhi::ICommandRecorder& commands) {
                commands.beginFullExtentPass({spatial->inputPass(), spatial->inputFramebuffer(), size, {}});
                draw(commands);
                commands.endRenderPass();
            });
        for (auto sample : layer.samples) graph.use(pass, sample, RenderGraphUsage::Sampled, false);
        graph.attachment(pass, linear, RenderGraphUsage::ColorAttachment, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        layer.samples = {spatial->prepareDisplay(graph, linear, mode, diagnostic, trace)};
        layer.draw = [spatial, mode, srgb = grade.encodeSrgb, diagnostic, trace](rhi::ICommandRecorder& commands) {
            spatial->resolve(commands, mode, srgb, diagnostic, trace);
        };
    }
};
} // namespace

void registerSceneColorFeatures(ExecutableRenderFeatureRegistry&, Scope&);

void registerDisplayFeatures(ExecutableRenderFeatureRegistry& registry, Scope& scope) {
    registerSceneColorFeatures(registry, scope);
    registerBloomFeature(registry, scope);
    install<DisplayFeature>(registry, scope);
}
} // namespace azurerender::screen
