#include "runtime/ScreenCameraSource.hpp"
#include "render/UniversalFrameData.hpp"
#include "runtime/Level.hpp"
#include "rhi/NullRhi.hpp"
#include "../support/Check.hpp"

#include <cmath>
#include <iostream>

using namespace azurerender;
namespace {
class Probe final : public ISceneRenderer {
public:
    explicit Probe(std::vector<float>& observations) : fovs(observations) {}
    std::string_view name() const noexcept override { return "probe"; }
    SceneRendererCapabilities capabilities() const override { return {false, false, {"Beauty"}}; }
    void onLoad(const RenderContext&) override {}
    void onUnload(const RenderContext&) override {}
    void onSwapchainRecreate(const RenderContext&) override {}
    void updateFrame(const SceneFrameData& frame) override { fovs.push_back(frame.camera.view.fov); }
    void recordScene(const RenderContext&) override {}
    void registerViewPasses(RenderGraph& graph, const SceneGraphResources& resources,
                            const RenderContext& context, RenderGraphBlackboard& board) override {
        AZURE_TEST_CHECK(board.require(kRendererProfile).id == "standard-3d");
        AZURE_TEST_CHECK(board.require(universal::resources).depth == resources.depth);
        AZURE_TEST_CHECK(board.require(universal::camera).camera.view.fov == fovs.back());
        AZURE_TEST_CHECK(!board.find(universal::opaqueColor) && !board.find(universal::resolved));
        board.publish(universal::opaqueColor, resources.color);
        registerPasses(graph, resources, context);
    }
    std::vector<float>& fovs;
};

void checkSource() {
    Level level;
    AZURE_TEST_CHECK(ScreenCameraSource::preload(level).empty());
    level.components["overlay"]["azure.screen-glitch"] = nlohmann::json::object();
    AZURE_TEST_CHECK(ScreenCameraSource::preload(level).size() == 1);
    ScreenEffectInputs effects;
    effects.glitch = ScreenEffectInputs::Glitch{{}, 0, .1F, 5.F, 1, .2F, true, 60, .05F, 80};
    RenderCamera primary;
    primary.view.projectionOffsetX = .1F;
    const auto& profile = RendererProfile::named("standard-3d");
    auto requests = ScreenCameraSource::collect(effects, primary, profile);
    AZURE_TEST_CHECK(requests.size() == 1 && requests[0].camera && !requests[0].sample);
    const auto& lens = requests[0].camera->view;
    AZURE_TEST_CHECK(std::abs(lens.fov - 1.04719755F) < 1.e-5F && lens.projectionOffsetX == 0);
    AZURE_TEST_CHECK(primary.view.projectionOffsetX == .1F && lens.nearPlane == .05F && lens.farPlane == 80);
    effects.glitch->cameraActive = false;
    effects.glitch->ratio = .5F;
    requests = ScreenCameraSource::collect(effects, primary, profile);
    AZURE_TEST_CHECK(requests[0].sample && !requests[0].camera);
    AZURE_TEST_CHECK(ScreenCameraSource::collect(effects, primary, RendererProfile::named("depth-only")).empty());
}

void checkFeatureCameras() {
    FeatureCameraStack cameras;
    cameras.targets = {{"mirror", 7, {}, {"source"}}, {"source", 3, {}, {}}};
    cameras.targets.front().camera.view.position[0] = 12;
    CameraTargetViews::resolveFeatureCameras(cameras);
    AZURE_TEST_CHECK(cameras.targets.size() == 2 && cameras.targets[0].id == "source");
    AZURE_TEST_CHECK(cameras.targets[1].handle == 7 && cameras.targets[1].camera.view.position[0] == 12);
    AZURE_TEST_CHECK(cameras.base.view.position[0] == 0);
    const auto rejected = [](FeatureCameraStack copy) {
        try {
            CameraTargetViews::resolveFeatureCameras(copy);
        } catch (const std::invalid_argument&) { return true; }
        return false;
    };
    cameras.targets[0].dependencies = {"mirror"};
    AZURE_TEST_CHECK(rejected(cameras));
    cameras.targets[0].dependencies.clear();
    cameras.targets[0].handle = 7;
    AZURE_TEST_CHECK(rejected(cameras));
}

void checkTargets(const char* shaders) {
    rhi::NullRhi backend;
    rhi::NullCommandRecorder commands;
    RenderContext context;
    RenderSettings settings;
    context.renderSettings = &settings;
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.commands = &commands;
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.depthFormat = context.shadowFormat = VK_FORMAT_D32_SFLOAT;
    context.shaderDirectory = shaders;
    SceneFrameData frame;
    frame.renderSettings = &settings;
    frame.sceneSnapshot = std::make_shared<scene::SceneDescription>();
    unsigned waits = 0;
    std::vector<float> fovs;
    CameraTargetViews::Factories factories{
        [&](const auto&) { return std::make_unique<Probe>(fovs); }, {}, [&] { ++waits; }};
    CameraTargetViews views;
    CameraTargetViews::Key key{"target", "revision"};
    CameraTextureRequest first{"z", {96, 64}, frame.camera, false};
    CameraTextureRequest second{"a", {48, 32}, frame.camera, true, {"z"}};
    first.camera->view.fov = .5F;
    second.camera->view.fov = 1.F;
    AZURE_TEST_CHECK(!views.staged(key));
    views.stage(key, {second, first}, context, "probe", factories);
    AZURE_TEST_CHECK(views.staged(key));
    AZURE_TEST_CHECK(views.prepare(nullptr, nullptr, 4));
    AZURE_TEST_CHECK(views.prepare(nullptr, nullptr, 4));
    views.activate(key, 0);
    AZURE_TEST_CHECK(!views.staged(key));
    views.prepareFrame({second, first}, context, frame, "probe", factories);
    const auto allocations = backend.allocator().statistics().liveImages;
    AZURE_TEST_CHECK(allocations > 0);
    RenderGraph graph;
    const auto samples = views.schedule(graph, frame, context, 1);
    AZURE_TEST_CHECK(backend.allocator().statistics().liveImages == allocations);
    AZURE_TEST_CHECK(samples.size() == 1 && samples.count("a"));
    AZURE_TEST_CHECK(fovs.size() == 2 && fovs[0] == .5F && fovs[1] == 1.F);
    std::string error;
    if (!graph.compile(error)) throw std::runtime_error(error);
    graph.execute(&commands);
    views.submitted(1);
    first.dependencies = {"a"};
    bool cycle = false;
    try { views.prepareFrame({first, second}, context, frame, "probe", factories); }
    catch (const std::invalid_argument&) { cycle = true; }
    AZURE_TEST_CHECK(cycle);
    second.camera.reset();
    views.prepareFrame({second}, context, frame, "probe", factories);
    RenderGraph cached;
    const auto reuse = views.schedule(cached, frame, context, 2);
    AZURE_TEST_CHECK(reuse.at("a").view == samples.at("a").view && fovs.size() == 2);
    views.cancel(2);
    views.clear(1);
    AZURE_TEST_CHECK(waits == 0 && backend.allocator().statistics().liveImages == allocations);
    views.complete(1);
    AZURE_TEST_CHECK(waits == 0 && backend.allocator().statistics().liveImages == 0);
}
} // namespace

int main(int argc, char** argv) try {
    AZURE_TEST_CHECK(argc == 2);
    checkSource();
    checkFeatureCameras();
    checkTargets(argv[1]);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
