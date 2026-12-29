#include "app/ScenePlaybackInput.hpp"
#include "render/RenderFrameSnapshot.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/GltfLoader.hpp"
#include "render/MotionVectorTarget.hpp"
#include "render/RenderSettings.hpp"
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
    const auto advance = [&](float delta) {
        SceneFrameData input;
        input.deltaSeconds = delta;
        playback.publish(playback.prepare(input, nullptr));
    };
    auto check = [&](std::size_t clip, float time, bool playing) {
        const auto& state = playback.current();
        require(state.clip == clip && state.seconds == time && state.playing == playing,
                "playback state");
        require(state.clipForMesh(0, 3) == clip && state.clipForMesh(1, 3) == 0 &&
                    state.clipForMesh(2, 3) == 0 && state.clipForMesh(0, 1) == 0,
                "per mesh default");
    };
    check(0, 0, true);
    float elapsed = 0;
    for (int i = 0; i < 60; ++i) {
        advance(1.F / 60);
        elapsed += 1.F / 60;
        check(0, elapsed, true);
    }
    auto key = [&](int code) { dispatchPlaybackKey(playback, code, GLFW_PRESS, clips); };
    auto count = [] {
        std::size_t size = 0;
        RuntimeDiagnostics::instance().visitMessages([&](const auto& log) { size = log.size(); });
        return size;
    };
    const auto before = count();
    for (int code : {GLFW_KEY_F4, GLFW_KEY_F11, GLFW_KEY_7, GLFW_KEY_8, GLFW_KEY_9}) {
        dispatchPlaybackKey(playback, code, GLFW_RELEASE, clips);
        dispatchPlaybackKey(playback, code, GLFW_REPEAT, clips);
        check(0, elapsed, true);
    }
    key(GLFW_KEY_SPACE);
    check(0, elapsed, true);
    require(count() == before, "unexpected diagnostic");
    key(GLFW_KEY_F4);
    advance(3);
    check(0, elapsed, false);
    key(GLFW_KEY_7);
    check(2, 0, false);
    key(GLFW_KEY_8);
    check(0, 0, false);
    key(GLFW_KEY_8);
    check(1, 0, false);
    key(GLFW_KEY_F11);
    check(1, 0, true);
    advance(.25F);
    playback.setPlaying(false);
    key(GLFW_KEY_9);
    check(1, .25F, false);
    RuntimeDiagnostics::instance().visitMessages([](const auto& log) {
        require(!log.empty() && log.back() == "Animation: middle index 1 time 0.250000s paused",
                "diagnostic line");
    });
    playback.setPlaying(true);
    check(1, 0, true);
    advance(.5F);
    playback.setPlaying(true);
    check(1, 0, true);
    advance(1);
    LoadedAsset primary, secondary;
    primary.animations = clips;
    secondary.animations = clips;
    RendererSceneState scene;
    scene.asset = &primary;
    scene.pickables = {{"a", &primary}, {"b", &secondary}};
    SceneFrameData authored;
    authored.animations = {{"a", 2}, {"b", 1}};
    const auto candidate = playback.prepare(authored, &scene);
    check(1, 1, true);
    playback.publish(candidate);
    check(2, 1, true);
    authored.animations = {{"b", 1}};
    playback.publish(playback.prepare(authored, &scene));
    check(2, 1, true);
    authored.animations = {{"a", 99}};
    playback.publish(playback.prepare(authored, &scene));
    check(2, 1, true);
    playback.restart();
    check(2, 0, true);
    playback.setPlaying(false);
    playback.resetForReuse();
    check(0, 0, false);
    playback.resetForLoad();
    check(0, 0, true);
    clips.clear();
    advance(.5F);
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
    advance(1);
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
        Bridge playback;
        const auto key = [&](int code, int action) {
            dispatchPlaybackKey(playback, code, action, host.sceneState()->asset->animations);
        };
        input.deltaSeconds = .25F;
        const auto frame = [&](std::size_t clip, const char* expected) {
            input.playback = playback.prepare(input, host.sceneState());
            const RenderFrameSnapshot frozen(input);
            input.playback = {};
            host.updateFrame(frozen.frame());
            playback.publish(frozen.frame().playback);
            host.onFrameAbandoned();
            // A new view or a re-declaration of this frame cannot advance time.
            host.updateFrame(frozen.frame());
            std::ostringstream hud, manifest;
            host.appendHudText(hud);
            host.appendCaptureManifestFields(manifest);
            const auto state = nlohmann::json::parse("{" + manifest.str() + "\"end\":true}");
            require(hud.str().find(expected) == 0, "unexpected HUD");
            require(state.at("animationIndex") == clip &&
                        state.at("animation") == mesh.animations.at(clip).name,
                    "published clip");
            require(state.at("uniqueMeshes") == 2, "additional mesh fixture");
            key(GLFW_KEY_9, GLFW_PRESS);
            host.onFrameAbandoned();
        };
        frame(0, "ANIM : idle  0.25/2.00 S  PLAYING\n");
        key(GLFW_KEY_F4, GLFW_PRESS);
        frame(0, "ANIM : idle  0.25/2.00 S  PAUSED\n");
        key(GLFW_KEY_7, GLFW_PRESS);
        frame(1, "ANIM : turn  0.00/2.00 S  PAUSED\n");
        key(GLFW_KEY_8, GLFW_RELEASE);
        key(GLFW_KEY_8, GLFW_REPEAT);
        frame(1, "ANIM : turn  0.00/2.00 S  PAUSED\n");
        key(GLFW_KEY_F11, GLFW_PRESS);
        frame(1, "ANIM : turn  0.25/2.00 S  PLAYING\n");
        playback.setPlaying(true);
        frame(1, "ANIM : turn  0.25/2.00 S  PLAYING\n");
        key(GLFW_KEY_8, GLFW_PRESS);
        frame(0, "ANIM : idle  0.25/2.00 S  PLAYING\n");
        input.animations.resize(2);
        input.animations[0].node = "object-0";
        input.animations[0].clip = 1;
        input.animations[1].node = "object-1";
        input.animations[1].clip = 0;
        frame(1, "ANIM : turn  0.50/2.00 S  PLAYING\n");
        input.animations.clear();
        frame(1, "ANIM : turn  0.75/2.00 S  PLAYING\n");
        playback.setPlaying(false);
        require(host.reuseScene(context), "reuse playback");
        playback.resetForReuse();
        frame(0, "ANIM : idle  0.00/2.00 S  PAUSED\n");
        playback.restart();
        frame(0, "ANIM : idle  0.25/2.00 S  PLAYING\n");
        key(GLFW_KEY_F4, GLFW_PRESS);
        key(GLFW_KEY_F4, GLFW_PRESS);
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
