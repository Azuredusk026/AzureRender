#include "render/features/bloom/ProgressiveBloom.hpp"
#include "render/features/screen_effects/ScreenFeatureContext.hpp"
#include "render/reload/ComputeProgram.hpp"
#include "render/reload/RenderReloadService.hpp"
#include "resources/BinaryFile.hpp"

namespace azurerender::screen {
namespace {

class BloomFeature final : public IExecutableRenderFeature {
    Scope& scope;
    std::unique_ptr<BloomPyramid> pyramid;
    std::unique_ptr<ProgressiveBloom> progressive;

public:
    static constexpr auto id = "bloom";
    explicit BloomFeature(Scope& s) : scope(s) {}
    std::string_view name() const noexcept override { return id; }

    void attach(const RenderContext& context) override {
        const auto& config = scope.config.bloom;
        auto& status = scope.status.bloom;
        if (!config.levels) return;
        if (!context.computeShaders || !context.rgba16fStorageImage) {
            status.fallback = "compute-format";
            return;
        }
        const auto views = scope.targets.colorViews();
        try {
            if (config.reconstruction == BloomReconstruction::Normalized) {
                const auto code = readBinaryFile(context.shaderDirectory + "/bloom_downsample.comp.spv");
                pyramid = std::make_unique<BloomPyramid>(*context.rhi, context.renderExtent, config.levels,
                                                         config.budget, views, code, config.wide);
                const auto& layout = pyramid->layout();
                status.base = layout.base;
                status.availableLevels = layout.levels;
                status.bytes = layout.bytes;
                status.allocated = pyramid->allocatedBytes();
                status.wide = pyramid->wide();
            } else {
                const auto code = readBinaryFile(context.shaderDirectory + "/bloom_progressive.comp.spv");
                progressive = std::make_unique<ProgressiveBloom>(*context.rhi, context.renderExtent, config.levels,
                    config.budget, views, code, config.reconstruction, config.resolution);
                const auto& plan = progressive->plan();
                status.base = plan.steps.front().extent;
                status.availableLevels = plan.levels;
                status.bytes = plan.bytes;
                status.allocated = progressive->allocatedBytes();
                status.wide = config.reconstruction == BloomReconstruction::ProgressiveWide;
            }
            status.spread = static_cast<unsigned>(config.spread * 255.F + .5F);
            auto settings = RenderReloadSettings::development(std::filesystem::u8path(context.shaderDirectory));
            if (settings.enabled()) {
                auto& program = pyramid ? pyramid->program() : progressive->program();
                scope.status.bloomReload = program.watch(std::move(settings),
                    pyramid ? "bloom_downsample.comp.spv" : "bloom_progressive.comp.spv", scope.retired);
            }
        } catch (const std::exception& error) {
            status.fallback = error.what();
        }
    }

    void prepare(const SceneFrameData& frame) override {
        if (scope.status.bloomReload)
            (pyramid ? pyramid->program() : progressive->program()).poll(scope.input().submitted);
        const auto& settings = frame.renderSettings->bloom;
        if (!settings.enabled || settings.strength <= 0 || scope.input().bloom == DisplayPipelines::Bloom::Disabled)
            return;
        const auto index = scope.context().imageIndex;
        if (progressive) {
            scope.bloomView = progressive->view(index);
            scope.bloomSampler = progressive->sampler();
        } else if (pyramid) {
            scope.bloomView = pyramid->view(index);
            scope.bloomSampler = pyramid->sampler();
        }
    }

    void declarePasses(RenderGraph& graph, const SceneGraphResources&, const RenderContext& context,
                       RenderGraphBlackboard& board) override {
        if (!scope.bloomView) return;
        const auto& settings = scope.settings();
        const auto& bloom = settings.bloom;
        const auto source = board.require(universal::resolved).color;
        auto& status = scope.status.bloom;
        if (progressive) {
            const auto inputs = progressive->schedule(graph, context.imageIndex, source, bloom.threshold,
                                                      bloom.softKnee, bloom.scatter.value_or(status.scatter()));
            board.publish(bloomInputs, inputs);
        } else {
            const auto signal = settings.grade.sceneLinear ? BloomExtraction::PerChannel : BloomExtraction::FilterDefault;
            const auto reduction = settings.grade.sceneLinear ? BloomReduction::Karis : BloomReduction::Spatial;
            const auto inputs = pyramid->schedule(graph, context.imageIndex, source, bloom.threshold,
                                                  bloom.softKnee, signal, reduction);
            board.publish(bloomInputs, inputs);
        }
        status.appliedLevels = status.availableLevels;
    }

    void detach(const RenderContext&) noexcept override {
        scope.status.bloomReload = nullptr;
        scope.bloomView = VK_NULL_HANDLE;
        scope.bloomSampler = VK_NULL_HANDLE;
        progressive.reset();
        pyramid.reset();
    }
};
} // namespace

void registerBloomFeature(ExecutableRenderFeatureRegistry& registry, Scope& scope) {
    install<BloomFeature>(registry, scope);
}
} // namespace azurerender::screen
