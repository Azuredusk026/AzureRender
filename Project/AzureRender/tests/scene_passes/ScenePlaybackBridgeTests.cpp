#include "render/scene_passes/ScenePlaybackBridge.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "rhi/NullRhi.hpp"
#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
using namespace azurerender;
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
using Bridge = ScenePlaybackBridge;
void verifyBridge() {
    std::vector<AssetAnimation> clips(3);
    clips[0].name = "start";
    clips[1].name = "middle";
    clips[2].name = "end";
    Bridge playback;
    auto check = [&](std::size_t clip, float time, bool playing) {
        require(playback.clip() == clip && playback.time() == time && playback.playing() == playing,
                "playback state");
        require(playback.clipForMesh(0) == clip && playback.clipForMesh(1) == 0 &&
                    playback.clipForMesh(2) == 0,
                "per mesh default");
    };
    check(0, 0, true);
    float elapsed = 0;
    for (int i = 0; i < 60; ++i) {
        playback.advance(1.F / 60);
        elapsed += 1.F / 60;
        check(0, elapsed, true);
    }
    auto key = [&](int code) { playback.onKey(code, GLFW_PRESS, clips); };
    auto count = [] {
        std::size_t size = 0;
        RuntimeDiagnostics::instance().visitMessages([&](const auto& log) { size = log.size(); });
        return size;
    };
    const auto before = count();
    for (int code : {GLFW_KEY_F4, GLFW_KEY_F11, GLFW_KEY_7, GLFW_KEY_8, GLFW_KEY_9}) {
        playback.onKey(code, GLFW_RELEASE, clips);
        playback.onKey(code, GLFW_REPEAT, clips);
        check(0, elapsed, true);
    }
    key(GLFW_KEY_SPACE);
    check(0, elapsed, true);
    require(count() == before, "unexpected diagnostic");
    key(GLFW_KEY_F4);
    playback.advance(3);
    check(0, elapsed, false);
    key(GLFW_KEY_7);
    check(2, 0, false);
    key(GLFW_KEY_8);
    check(0, 0, false);
    key(GLFW_KEY_8);
    check(1, 0, false);
    key(GLFW_KEY_F11);
    check(1, 0, true);
    playback.advance(.25F);
    playback.setPlaying(false);
    key(GLFW_KEY_9);
    check(1, .25F, false);
    RuntimeDiagnostics::instance().visitMessages([](const auto& log) {
        require(!log.empty() && log.back() == "Animation: middle index 1 time 0.250000s paused",
                "diagnostic line");
    });
    playback.setPlaying(true);
    check(1, 0, true);
    playback.advance(.5F);
    playback.setPlaying(true);
    check(1, 0, true);
    playback.advance(1);
    playback.presented(0, 2);
    check(2, 1, true);
    playback.presented(1, 1);
    check(2, 1, true);
    playback.restart();
    check(2, 0, true);
    playback.setPlaying(false);
    playback.resetForReuse();
    check(0, 0, false);
    playback.resetForLoad();
    check(0, 0, true);
    clips.clear();
    playback.advance(.5F);
    key(GLFW_KEY_7);
    key(GLFW_KEY_8);
    key(GLFW_KEY_9);
    check(0, .5F, true);
    RuntimeDiagnostics::instance().visitMessages([](const auto& log) {
        require(!log.empty() && log.back() == "Animation: none index 0 time 0.500000s playing",
                "empty diagnostic");
    });
    playback.apply(Bridge::Command::TogglePause, clips);
    check(0, .5F, false);
    playback.apply(Bridge::Command::Restart, clips);
    check(0, 0, true);
    clips.resize(1);
    playback.advance(1);
    key(GLFW_KEY_7);
    check(0, 0, true);
}

void verifyRenderer(const char* shaders, bool indexed, bool compute, bool outlined) {
    rhi::NullRhi backend;
    RenderSettings settings;
    settings.antiAliasing = 3;
    settings.faceSdfFeature = settings.showcasePlatformFeature = false;
    settings.characterPresentation.platformEnabled = false;
    settings.innerOutlineEnabled = false;
    settings.silhouetteOutlineEnabled = false;
    settings.sceneLightingEnabled = true;
    RenderContext context;
    context.rhi = &backend;
    context.allocator = &backend.allocator();
    context.shaderDirectory = shaders;
    context.renderExtent = context.swapchainExtent = {64, 48};
    context.depthFormat = context.shadowFormat = VK_FORMAT_D32_SFLOAT;
    context.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    context.bindlessTextures = indexed;
    context.computeSkinning = compute;
    context.sceneWorldCoordinates = true;
    context.cullingEnabled = false;
    context.renderSettings = &settings;
    auto& limits = context.descriptorLimits;
    limits.maxPerStageDescriptorSamplers = limits.maxDescriptorSetSamplers = 4096;
    limits.maxPerStageDescriptorSampledImages = limits.maxDescriptorSetSampledImages = 4096;
    limits.maxPerStageResources = 4096;
    limits.maxImageDimension2D = 4096;
    const auto root = std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR);
    context.rampAtlasPath = (root / "assets_public/toon_ramp_atlas.ppm").string();
    auto mesh = loadGltfAsset((root / "assets_public/scene_inspector/assets/cube.gltf").string());
    mesh.primitives.resize(1);
    mesh.primitives[0].materialIndex = 0;
    mesh.materials.resize(1);
    mesh.hasSkin = false;
    mesh.animations.resize(2);
    mesh.animations[0].name = "idle";
    mesh.animations[1].name = "turn";
    for (auto& animation : mesh.animations)
        animation.endTime = 2;
    mesh.morphRanges.clear();
    mesh.morphTargetCount = 0;
    auto& material = mesh.materials[0];
    material.materialFeatures = MaterialFeatureNeutralFallback;
    material.materialClass = AssetMaterialClass::Generic;
    if (outlined) {
        material.materialFeatures |= MaterialFeatureSilhouetteOutline;
        material.outlineSurface.present = true;
        material.outlineSurface.width = .75F;
    }
    material.name = "quoted\\name\"";
    material.radianceScale = 0.75F;
    std::map<std::string, std::shared_ptr<const LoadedAsset>> prepared{
        {"playback-fixture/cube.gltf", std::make_shared<const LoadedAsset>(mesh)}};
    auto secondary = mesh;
    secondary.animations.resize(1);
    prepared.emplace("playback-fixture/secondary.gltf", std::make_shared<const LoadedAsset>(secondary));
    context.preparedMeshes = &prepared;
    context.scene.resources.push_back({"cube", "playback-fixture/cube.gltf"});
    context.scene.resources.push_back({"secondary", "playback-fixture/secondary.gltf"});
    for (unsigned i = 0; i < 2; ++i) {
        scene::SceneNodeDesc node;
        node.id = "object-" + std::to_string(i);
        node.resourceId = i ? "secondary" : "cube";
        node.translation[0] = i ? .3F : -.3F;
        context.scene.nodes.push_back(node);
    }
    context.sceneRenderPass = backend.createRenderPass({});
    context.shadowRenderPass = backend.createRenderPass({});
    {
        MotionVectorTarget target(backend, backend.allocator(), context.renderExtent, context.depthFormat,
                                  {reinterpret_cast<VkImageView>(0x1000)});
        context.motionOutput = &target;
        CharacterSceneRenderer renderer;

        renderer.onLoad(context);
        SceneFrameData input;
        input.renderSettings = &settings;
        input.cameraPosition[2] = 3;
        input.swapchainWidth = 64;
        input.swapchainHeight = 48;
        ISceneRenderer& host = renderer;
        input.deltaSeconds = .25F;
        const auto frame = [&](std::size_t clip, const char* expected) {
            host.updateFrame(input);
            std::ostringstream hud, manifest;
            host.appendHudText(hud);
            host.appendCaptureManifestFields(manifest);
            const auto state = nlohmann::json::parse("{" + manifest.str() + "\"end\":true}");
            require(hud.str().find(expected) == 0, "unexpected HUD");
            require(state.at("animationIndex") == clip &&
                        state.at("animation") == mesh.animations.at(clip).name,
                    "published clip");
            require(state.at("uniqueMeshes") == 2, "additional mesh fixture");
            host.onAnimationKey(GLFW_KEY_9, GLFW_PRESS);
            host.onFrameAbandoned();
        };
        frame(0, "ANIM : idle  0.25/2.00 S  PLAYING\n");
        host.onAnimationKey(GLFW_KEY_F4, GLFW_PRESS);
        frame(0, "ANIM : idle  0.25/2.00 S  PAUSED\n");
        host.onAnimationKey(GLFW_KEY_7, GLFW_PRESS);
        frame(1, "ANIM : turn  0.00/2.00 S  PAUSED\n");
        host.onAnimationKey(GLFW_KEY_8, GLFW_RELEASE);
        host.onAnimationKey(GLFW_KEY_8, GLFW_REPEAT);
        frame(1, "ANIM : turn  0.00/2.00 S  PAUSED\n");
        host.onAnimationKey(GLFW_KEY_F11, GLFW_PRESS);
        frame(1, "ANIM : turn  0.25/2.00 S  PLAYING\n");
        host.setPlaybackPlaying(true);
        frame(1, "ANIM : turn  0.25/2.00 S  PLAYING\n");
        host.onAnimationKey(GLFW_KEY_8, GLFW_PRESS);
        frame(0, "ANIM : idle  0.25/2.00 S  PLAYING\n");
        input.animations.resize(2);
        input.animations[0].node = "object-0";
        input.animations[0].clip = 1;
        input.animations[1].node = "object-1";
        input.animations[1].clip = 0;
        frame(1, "ANIM : turn  0.50/2.00 S  PLAYING\n");
        input.animations.clear();
        frame(1, "ANIM : turn  0.75/2.00 S  PLAYING\n");
        host.setPlaybackPlaying(false);
        require(host.reuseScene(context), "reuse playback");
        frame(0, "ANIM : idle  0.00/2.00 S  PAUSED\n");
        host.restartPlayback();
        frame(0, "ANIM : idle  0.25/2.00 S  PLAYING\n");
        host.onAnimationKey(GLFW_KEY_F4, GLFW_PRESS);
        host.onAnimationKey(GLFW_KEY_F4, GLFW_PRESS);
        frame(0, "ANIM : idle  0.50/2.00 S  PLAYING\n");
        renderer.onUnload(context);
    }
    backend.destroyRenderPass(context.sceneRenderPass);
    backend.destroyRenderPass(context.shadowRenderPass);
    require(!backend.allocator().statistics().liveImages && !backend.allocator().statistics().liveBuffers,
            "renderer lifetime");
}
} // namespace
int main(int argc, char** argv) try {
    require(argc == 2, "Expected shaders");

    verifyBridge();
    for (bool indexed : {false, true})
        for (bool compute : {false, true})
            for (bool outlined : {false, true})
                verifyRenderer(argv[1], indexed, compute, outlined);
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
