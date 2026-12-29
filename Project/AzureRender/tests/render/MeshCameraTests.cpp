#include "scenes/CharacterSceneRenderer.hpp"
#include "scenes/mesh/MeshSurfaceGraph.hpp"
#include "render/UniversalFrameData.hpp"
#include "runtime/CameraTargetViews.hpp"
#include "rhi/NullRhi.hpp"
#include "../support/Check.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>

using namespace azurerender;
namespace {

unsigned resolutions = 0;
void dispatch(FeatureCameraStack& stack) {
    AZURE_TEST_CHECK(stack.base.view.position[2] == 5 && stack.base.view.projectionOffsetX == .1F);
    AZURE_TEST_CHECK(stack.targets.size() == 1 && stack.targets[0].id == "planar.wall");
    CameraTargetViews::resolveFeatureCameras(stack);
    ++resolutions;
}

void exercise(const char* shaders) {
    rhi::NullRhi backend;
    CharacterSceneRenderer renderer;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.shaderDirectory = shaders;
    context.renderExtent = {160, 120};
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.depthFormat = VK_FORMAT_D32_SFLOAT;
    context.sceneWorldCoordinates = true;
    context.resolveFeatureCameras = &dispatch;
    auto& limits = context.descriptorLimits;
    limits.maxImageDimension2D = 4096;
    limits.maxPerStageResources = 4096;
    limits.maxPerStageDescriptorSamplers = limits.maxDescriptorSetSamplers = 4096;
    limits.maxPerStageDescriptorSampledImages = limits.maxDescriptorSetSampledImages = 4096;
    const auto assets = std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR) / "assets_public";
    context.rampAtlasPath = (assets / "toon_ramp_atlas.ppm").string();
    context.scene.resources.push_back({"cube", (assets / "scene_inspector/assets/cube.gltf").string()});
    scene::SceneNodeDesc cube, plane;
    cube.id = cube.resourceId = "cube";
    plane.id = "wall";
    plane.translation[2] = -1;
    auto components = std::make_shared<scene::RenderComponentSet>();
    scene::PlanarReflector reflector;
    reflector.enabled = true;
    components->values.emplace(scene::PlanarReflector::kTypeId, reflector);
    plane.renderComponents = std::move(components);
    context.scene.nodes = {cube, plane};

    RenderSettings settings;
    settings.faceSdfFeature = false;
    settings.showcasePlatformFeature = false;
    settings.sceneLightingEnabled = true;
    CameraViewDescriptor camera;
    camera.position = {0, 0, 5};
    camera.target = {0, 0, 0};
    camera.projectionOffsetX = .1F;
    settings.cameraView = camera;
    context.renderSettings = &settings;
    renderer.onLoad(context);
    const auto* features = renderer.sceneFeatures();
    const std::vector<std::string_view> expected{
        "skinning-culling", "shadows", "outline-post", "reflections", "opaque-transparent"};
    AZURE_TEST_CHECK(features && features->size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i)
        AZURE_TEST_CHECK(features->at(i) && features->at(i)->name() == expected[i]);
    SceneFrameData frame;
    frame.swapchainWidth = 160;
    frame.swapchainHeight = 120;
    frame.cameraPosition[2] = 5;
    frame.renderSettings = &settings;
    auto record = [&](unsigned slot, bool enabled) {
        settings.sceneLightingEnabled = enabled;
        frame.currentFrame = context.currentFrame = slot;
        renderer.updateFrame(frame);
        RenderGraph graph;
        RenderGraphBlackboard board;
        SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                      graph.addResource("normal"), graph.addResource("shadow")};
        renderer.registerViewPasses(graph, resources, context, board);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        AZURE_TEST_CHECK(board.require(planarRadiance).has_value());
        const auto& inputs = board.require(characterReflectionInputs);
        AZURE_TEST_CHECK(board.require(universal::opaqueColor) == inputs.color);
        AZURE_TEST_CHECK(inputs.depthAttachment != inputs.sampledDepth);
        AZURE_TEST_CHECK(board.find(meshSurfaceSnapshot) && board.find(sceneBuffers));
        const auto& passes = graph.passes();
        const auto pass = [&](std::string_view name) {
            auto it = std::find_if(passes.begin(), passes.end(), [&](const auto& p) { return p.name == name; });
            AZURE_TEST_CHECK(it != passes.end());
            return it - passes.begin();
        };
        AZURE_TEST_CHECK(pass("character-planar-view") < pass("character-opaque-depth"));
        AZURE_TEST_CHECK(pass("character-opaque-depth") < pass("character-main"));
        const auto* target = board.find(planarCamera);
        AZURE_TEST_CHECK(bool(target) == enabled);
        if (enabled) {
            AZURE_TEST_CHECK(target->handle == slot + 1 && target->id == "planar.wall");
            const auto& lens = target->camera.view;
            AZURE_TEST_CHECK(lens.position[2] == -7 && lens.target[2] == -2);
            AZURE_TEST_CHECK(lens.projectionOffsetX == -.1F && lens.up == camera.up);
            AZURE_TEST_CHECK(settings.cameraView->position == camera.position);
        }
        return graph;
    };
    const auto checkDraws = [](const RenderGraph& graph, bool enabled) {
        const auto& passes = graph.passes();
        const auto it = std::find_if(passes.begin(), passes.end(),
                                     [](const auto& p) { return p.name == "character-planar-view"; });
        AZURE_TEST_CHECK(it != passes.end());
        rhi::NullCommandRecorder recorder;
        it->recordCommands(recorder);
        AZURE_TEST_CHECK(std::any_of(recorder.calls.begin(), recorder.calls.end(),
                                      [](const auto& call) { return call.name == "drawIndexed"; }) == enabled);
    };
    auto active = record(0, true);
    auto clear = record(1, false);
    AZURE_TEST_CHECK(resolutions == 1);
    checkDraws(active, true);
    checkDraws(clear, false);
    checkDraws(record(1, true), true);
    AZURE_TEST_CHECK(resolutions == 2);
    renderer.onUnload(context);
    const auto stats = backend.allocator().statistics();
    AZURE_TEST_CHECK(!stats.liveImages && !stats.liveBuffers);
}
} // namespace

int main(int argc, char** argv) try {
    AZURE_TEST_CHECK(argc == 2);
    exercise(argv[1]);
    std::cout << "Planar target camera and frozen frame checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
