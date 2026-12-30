#include "render/features/screen_effects/ScreenFeatureContext.hpp"

#include "render/BloomPyramid.hpp"
#include "render/features/color_grading/SceneLinearPass.hpp"
#include "render/SpatialAntiAliasing.hpp"
#include "render/features/screen_effects/DisplayBindings.hpp"
#include "resources/BinaryFile.hpp"

namespace azurerender::screen {
namespace {
constexpr RenderGraphKey<BloomPyramid::Inputs> bloomInputs{"azure.screen.bloom"};

bool usesPyramid(const BloomSettings& bloom, DisplayPipelines::Bloom mode) {
    return bloom.enabled && bloom.strength > 0 && mode != DisplayPipelines::Bloom::Disabled;
}

class BloomFeature final : public IExecutableRenderFeature {
    Scope& scope;
    std::unique_ptr<BloomPyramid> pyramid;
    bool enabled = false;

public:
    static constexpr auto id = "bloom";
    explicit BloomFeature(Scope& s) : scope(s) {}
    std::string_view name() const noexcept override { return id; }
    void attach(const RenderContext& context) override {
        const auto& config = scope.config;
        auto& status = scope.status;
        if (!config.bloomLevels) return;
        if (!context.computeShaders || !context.rgba16fStorageImage) {
            status.bloomFallback = "compute-format";
            return;
        }
        try {
            const auto code = readBinaryFile(context.shaderDirectory + "/bloom_downsample.comp.spv");
            pyramid = std::make_unique<BloomPyramid>(*context.rhi, context.renderExtent, config.bloomLevels,
                         config.bloomBudget, scope.targets.colorViews(), code, config.wideBloom);
            status.bloomSpread = static_cast<unsigned>(config.bloomSpread * 255.F + .5F);
            scope.pyramid = pyramid.get();
            status.bloomBase = pyramid->layout().base;
            status.availableLevels = pyramid->layout().levels;
            status.bloomBytes = pyramid->layout().bytes;
            status.bloomAllocated = pyramid->allocatedBytes();
            status.wideBloom = pyramid->wide();
        } catch (const std::exception& error) {
            status.bloomFallback = error.what();
        }
    }
    void prepare(const SceneFrameData& frame) override {
        enabled = pyramid && usesPyramid(frame.renderSettings->bloom, scope.input().bloom);
    }
    void declarePasses(RenderGraph& graph, const SceneGraphResources&, const RenderContext& context,
                       RenderGraphBlackboard& board) override {
        if (!enabled) return;
        const auto& settings = scope.settings();
        const auto& bloom = settings.bloom;
        // Match the scene-linear local fallback, including isolated bloom views.
        const auto signal = settings.grade.sceneLinear ? BloomExtraction::PerChannel : BloomExtraction::FilterDefault;
        const auto reduction = settings.grade.sceneLinear ? BloomReduction::Karis : BloomReduction::Spatial;
        const auto inputs = pyramid->schedule(graph, context.imageIndex, board.require(universal::resolved).color,
                                              bloom.threshold, bloom.softKnee, signal, reduction);
        scope.status.appliedLevels = inputs.count;
        board.publish(bloomInputs, inputs);
    }
    void detach(const RenderContext&) noexcept override {
        scope.pyramid = nullptr;
        pyramid.reset();
    }
};

class DisplayFeature final : public IExecutableRenderFeature {
    Scope& scope;
    std::unique_ptr<DisplayPipelines> pipelines;
    VkDescriptorSetLayout layout{};
    std::unique_ptr<SceneLinearPass> sceneGrade;
    std::unique_ptr<DisplayBindings> bindings;
    bool useSceneGrade = false;

public:
    static constexpr auto id = "display";
    explicit DisplayFeature(Scope& s) : scope(s) {}
    std::string_view name() const noexcept override { return id; }
    void attach(const RenderContext& context) override {
        const auto& passes = scope.config.passes;
        layout = DisplayBindings::createLayout(*context.rhi);
        const DisplayPipelines::Targets targets{layout, passes.grade, passes.output, passes.showcase,
                                                 scope.config.bloomLevels > 0};
        pipelines = std::make_unique<DisplayPipelines>(*context.rhi, std::filesystem::u8path(context.shaderDirectory),
                                                       targets);
        bindings = std::make_unique<DisplayBindings>(*context.rhi, layout, context.maxFramesInFlight);
        scope.display = pipelines.get();
    }
    void detach(const RenderContext& context) noexcept override {
        scope.display = nullptr;
        bindings.reset();
        sceneGrade.reset();
        pipelines.reset();
        if (layout) context.rhi->destroyDescriptorSetLayout(layout);
        layout = VK_NULL_HANDLE;
    }
    void prepare(const SceneFrameData& frame) override {
        const auto& ctx = scope.context();
        const auto& input = scope.input();
        const auto index = ctx.imageIndex;
        const auto& settings = *frame.renderSettings;
        useSceneGrade = settings.grade.sceneLinear && !settings.diagnosticView &&
                 input.bloom != DisplayPipelines::Bloom::Isolated;
        if (useSceneGrade && !sceneGrade) sceneGrade = std::make_unique<SceneLinearPass>(ctx, pipelines->layout());
        const auto* pyramid = usesPyramid(settings.bloom, input.bloom) ? scope.pyramid : nullptr;
        bindings->prepare(ctx.currentFrame, {scope.targets.at(index), scope.config.sampler, ctx.shadowImageView,
                          ctx.shadowSampler, scope.view->temporal, pyramid, index,
                          useSceneGrade ? sceneGrade->view(ctx.currentFrame) : VK_NULL_HANDLE},
                          input.grid, settings.grade.lut);
        scope.status.lutDimension = bindings->lut().dimension();
        scope.status.lutDomain = bindings->lut().inputDomain();
        scope.hud = [this, buffer = input.hudBuffer, offset = input.hudOffset, count = input.hudCount,
                     ui = input.output.hud](rhi::ICommandRecorder& commands) {
            if (count) pipelines->recordHud(commands, buffer, offset, count);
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
        grade.bloomSpread = scope.status.bloomSpread;
        grade.wideBloom = scope.status.wideBloom;
        auto color = scene.color;
        if (useSceneGrade) {
            color = sceneGrade->schedule(graph, context.currentFrame, bindings->descriptor(context.currentFrame, true),
                                         settings, grade, color, resolved.mask, bloom);
            grade.sceneGraded = true;
            grade.bloom = DisplayPipelines::Bloom::Disabled;
            grade.bloomLevels = 0;
        }
        const auto descriptor = bindings->descriptor(context.currentFrame, grade.bloomLevels != 0);
        auto& layer = scope.composition.display;
        layer.draw = [this, grade, descriptor, &settings](rhi::ICommandRecorder& commands) {
            pipelines->recordGrade(commands, descriptor, settings, grade);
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
    install<BloomFeature>(registry, scope);
    install<DisplayFeature>(registry, scope);
}
} // namespace azurerender::screen
