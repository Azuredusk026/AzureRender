#include "extensions/RenderPipeline.hpp"
#include "render/UniversalFrameData.hpp"
#include "rhi/NullRhi.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace {
using namespace azurerender;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

struct Observation {
    UniversalCameraData camera;
    UniversalResourceData resources;
    UniversalLightData lights;
    UniversalShadowData shadows;
};

class Reader final : public IExecutableRenderFeature {
public:
    explicit Reader(Observation& observed) : observed_(observed) {}
    std::string_view name() const noexcept override { return "reader"; }
    RenderPassEvent passEvent(RenderFeatureStage) const noexcept override {
        return RenderPassEvent::BeforeComputePrepass;
    }
    void attach(const RenderContext&) override {}
    void prepare(const SceneFrameData&) override {}
    void detach(const RenderContext&) noexcept override {}
    void declarePasses(RenderGraph& graph, const SceneGraphResources&, const RenderContext& context,
                       RenderGraphBlackboard& board) override {
        const auto frame = context.frameContext(board);
        Observation frozen{frame.blackboard.require(universal::camera), frame.blackboard.require(universal::resources),
                           frame.blackboard.require(universal::lighting), frame.blackboard.require(universal::shadows)};
        // The board has already gone out of scope when the graph records this command.
        const auto pass = graph.addCommandPass("observe", [frozen = std::move(frozen), out = &observed_](auto& cmd) {
            *out = frozen;
            cmd.draw(frozen.camera.frameSlot + 1);
        });
        graph.markSideEffect(pass);
    }
private:
    Observation& observed_;
};

class EmptyScene final : public ISceneRenderer {
public:
    std::string_view name() const noexcept override { return "empty"; }
    SceneRendererCapabilities capabilities() const override { return {}; }
    void onLoad(const RenderContext&) override {}
    void onSwapchainRecreate(const RenderContext&) override {}
    void updateFrame(const SceneFrameData&) override {}
    void recordScene(const RenderContext&) override {}
    void onUnload(const RenderContext&) override {}
};

void verify() {
    static_assert(!std::is_copy_constructible_v<RenderFrameContext>);
    static_assert(!std::is_constructible_v<RenderFrameContext, RenderFrameBindings&&, RenderGraphBlackboard&>);
    static_assert(std::is_copy_constructible_v<RenderContext>);
    rhi::NullRhi backend;
    RenderContext host;
    host.rhi = &backend;
    host.currentFrame = 1;
    host.renderExtent = {320, 180};
    host.rasterizationSamples = VK_SAMPLE_COUNT_4_BIT;
    host.shadowMapSize = 1024;
    host.shadowCascadeCount = 2;
    host.mainLightShadowFilter = MainLightShadowFilter::Tent3;
    RenderGraphBlackboard board;
    const auto scoped = host.frameContext(board);
    check(host.deviceContext().rhi == &backend && &host.viewContext().renderExtent == &host.renderExtent &&
          &scoped.recording.currentFrame == &host.currentFrame, "The adapter must not copy device, view or slot");
    auto independent = host;
    independent.currentFrame = 0;
    independent.renderExtent = {96, 64};
    independent.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    check(scoped.recording.currentFrame == 1 && host.renderExtent.width == 320, "A view copy changed another view");

    Observation result;
    ExecutableRenderFeatureRegistry features;
    features.registerFactory({"reader", 1, {}, {}}, [&] { return std::make_unique<Reader>(result); });
    const auto open = [&](const RenderContext& context) {
        auto pipeline = composeRenderPipeline([] { return std::make_unique<EmptyScene>(); }, features,
                                              {"empty", {"reader"}});
        pipeline->onLoad(context);
        return pipeline;
    };
    auto main = open(host);
    auto preview = open(independent);
    std::weak_ptr<const scene::SceneDescription> retained;
    {
        auto snapshot = std::make_shared<scene::SceneDescription>();
        snapshot->lights.emplace_back().id = "key";
        retained = snapshot;
        RenderSettings settings;
        settings.sceneLightingEnabled = true;
        settings.localLightStrength = .25F;
        settings.shadowDistance = 32;
        auto features = std::make_shared<FeatureSettingsBag>();
        features->getOrAdd("test.grain", .25F);
        settings.featureSettings = std::move(features);
        SceneFrameData input;
        input.renderSettings = &settings;
        input.sceneSnapshot = snapshot;
        input.camera.view.fov = 1.2F;
        input.projectionExtent = {640, 360};
        main->updateFrame(input);
    }
    check(!retained.expired(), "Preparation lost the frame's immutable light snapshot");
    preview->updateFrame({});
    const auto draw = [&](ISceneRenderer& pipeline, const RenderContext& context) {
        RenderGraph graph;
        SceneGraphResources res{graph.addResource("color"), graph.addResource("depth"),
                                graph.addResource("normal"), graph.addResource("shadow")};
        pipeline.registerPasses(graph, res, context);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        rhi::NullCommandRecorder recorder;
        graph.execute(&recorder);
        check(std::count_if(recorder.calls.begin(), recorder.calls.end(), [&](const auto& call) {
            return call.name == "draw" && call.detail == std::to_string(context.currentFrame + 1);
        }) == 1, "Deferred recording lost the frame slot");
        check(result.resources.color == res.color && result.resources.motion == UINT32_MAX &&
              result.shadows.atlas == res.shadow, "Frame data points at the wrong attachment");
    };
    draw(*main, host);
    check(result.camera.frameSlot == 1 && result.camera.samples == VK_SAMPLE_COUNT_4_BIT &&
          result.camera.renderExtent.width == 320 && result.camera.projectionExtent.width == 640 &&
          result.camera.camera.view.fov == 1.2F, "Projection, raster or slot lost");
    check(result.camera.featureSettings && result.camera.featureSettings->find<float>("test.grain") &&
          *result.camera.featureSettings->find<float>("test.grain") == .25F, "View volume snapshot lost");
    check(result.lights.lights && result.lights.lights->at(0).id == "key" && result.lights.sceneLightingEnabled &&
          result.lights.localLightStrength == .25F && result.shadows.distance == 32 &&
          result.shadows.mapSize == 1024 && result.shadows.cascadeCount == 2 &&
          result.shadows.filter == MainLightShadowFilter::Tent3, "Prepared settings were not frozen");
    draw(*preview, independent);
    check(!result.lights.lights && !result.camera.featureSettings &&
          result.camera.renderExtent.width == 96 && result.camera.projectionExtent.width == 96 &&
          result.camera.frameSlot == 0 && result.camera.samples == VK_SAMPLE_COUNT_1_BIT,
          "A preview inherited main-view settings or attachments");
    main->updateFrame({});
    check(retained.expired(), "New frame retained old lights");
    draw(*main, host);
    check(!result.lights.lights && !result.lights.sceneLightingEnabled, "Light state leaked across frames");
    // Direct per-stage assembly shares one board. A view without an update
    // snapshot reads the host's fallback settings once, before any callback.
    RenderGraph stages;
    SceneGraphResources stageResources{};
    stageResources.shadow = stages.addResource("atlas");
    {
        RenderSettings settings;
        settings.localLightStrength = .75F;
        settings.shadowDistance = 12;
        settings.shadow.filter = MainLightShadowFilter::Nearest;
        independent.renderSettings = &settings;
        independent.scene.lights.emplace_back().id = "preview";
        RenderGraphBlackboard shared;
        preview->registerStagePasses(RenderFeatureStage::Shadow, stages, stageResources, independent, shared);
        independent.scene.lights.clear();
        independent.renderSettings = nullptr;
        preview->registerStagePasses(RenderFeatureStage::PostProcess, stages, stageResources, independent, shared);
    }
    std::string error;
    if (!stages.compile(error)) throw std::runtime_error(error);
    rhi::NullCommandRecorder commands;
    stages.execute(&commands);
    check(result.lights.lights && result.lights.lights->at(0).id == "preview" &&
          result.lights.localLightStrength == .75F && result.shadows.distance == 12 &&
          result.shadows.filter == MainLightShadowFilter::Nearest &&
          result.resources.shadow == stageResources.shadow && result.resources.depth == UINT32_MAX,
          "Stage assembly republished, aliased or lost its fallback inputs");
    main->onUnload(host);
    preview->onUnload(independent);
}
} // namespace

int main() try {
    verify();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
