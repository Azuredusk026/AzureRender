#include "render/scene_passes/SceneMotionPass.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/GltfLoader.hpp"
#include "render/MorphGpuData.hpp"
#include "render/MotionVectorTarget.hpp"
#include "render/RenderSettings.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "render/TemporalViewState.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include "rhi/NullRhi.hpp"
#include <filesystem>
#include <iostream>
#include <map>
#include <stdexcept>
#include <type_traits>
using namespace azurerender;
namespace {
using Pass = SceneMotionPass;
static_assert(!std::is_copy_constructible_v<Pass> && !std::is_move_constructible_v<Pass>);
void require(bool value, const char* why) {
    if (!value) throw std::runtime_error(why);
}
template <class E, class F> void reject(F fn) {
    try {
        fn();
    } catch (const E&) {
        return;
    }
    throw std::runtime_error("Expected rejection");
}
void verifyHistory(const std::string& shaders) {
    rhi::NullRhi backend;
    auto& allocator = backend.allocator();
    Pass pass;
    const TemporalPreparedFrame* frame = nullptr;
    const auto identity = motionIdentityMatrix();
    Pass::View camera{64, 48, 1, 1, identity, identity, 0, true};
    pass.prepareView(camera, frame);
    require(frame && !frame->previous, "first pending");
    pass.abandon(frame);
    require(!frame && !pass.view().pending(), "first abandoned");
    pass.prepareView(camera, frame);
    require(pass.submit(1, frame) && frame == &*pass.view().committed(), "first committed");
    auto committed = frame;
    pass.prepareView(camera, frame);
    require(frame->previousSubmission == 1 && frame->previous, "previous camera");
    require(!pass.submit(1, frame) && frame == committed && pass.view().pending(), "duplicate submission");
    pass.abandon(frame);
    pass.abandon(frame);
    require(frame == committed && !pass.view().pending(), "restore committed pointer");
    pass.clearHistory(frame);
    require(!frame && !pass.view().committed(), "clear publication");
    camera.width = 0;
    pass.prepareView(camera, frame);
    require(!frame, "empty viewport");
    camera.width = 64;
    {
        MotionVectorTarget target(backend, allocator, {64, 48}, VK_FORMAT_D32_SFLOAT,
                                  {reinterpret_cast<VkImageView>(0x1000)});
        Pass::Setup setup{nullptr, &target, shaders, 1, 2, true, true, true};
        reject<std::invalid_argument>([&] { pass.initialize(backend, allocator, setup); });
        require(!pass.enabled() && !pass.target(), "unsupported output published");
        setup.ellipse = false;
        auto& fake = static_cast<rhi::NullGpuAllocator&>(allocator);
        const std::string missing = shaders + "/not-present";
        reject<std::runtime_error>([&] {
            pass.initialize(backend, allocator, {nullptr, &target, missing, 1, 2, false, true, true});
        });
        require(!pass.target() && !pass.enabled() && !allocator.statistics().liveBuffers,
                "failed attachment published");
        pass.initialize(backend, allocator, setup);
        require(pass.target() == &target, "reflection target");
        reject<std::logic_error>([&] { pass.initialize(backend, allocator, setup); });
        rhi::GpuBuffer base;
        base.buffer = reinterpret_cast<VkBuffer>(0x2000);
        base.size = 1024;
        MotionVectorInputs bindings;
        bindings.instances = bindings.joints = bindings.weights = bindings.targets = bindings.outline = &base;
        bindings.coverage = {reinterpret_cast<VkImageView>(0x3000), reinterpret_cast<VkSampler>(0x4000)};
        bindings.colors = bindings.masks = {bindings.coverage};
        PackedMotionPoseFrame packed;
        packed.words.resize(PackedMotionPoseFrame::kHeaderWords);
        fake.allocationFailureAfter = 0;
        reject<std::bad_alloc>([&] { pass.encoder().prepare(0, packed, bindings); });
        fake.allocationFailureAfter = -1;
        require(!allocator.statistics().liveBuffers && pass.target() == &target, "partial upload");
        pass.encoder().prepare(0, packed, bindings);
        require(pass.encoder().previous(0).mapped && allocator.statistics().liveBuffers == 1, "upload retry");
        pass.prepareView(camera, frame);
        require(pass.submit(3, frame), "view re-entry");
        auto sampling = pass.prepareView(camera, frame);
        require(sampling.jitter == temporalJitterPixels(frame->sampleIndex) && frame->previousSubmission == 3,
                "jitter phase");
        SceneMeshStore store(allocator, [](const auto&, const auto&, VkDeviceSize) {}, 1);
        SceneMaterialTable materials;
        SceneInstanceSnapshot snapshot;
        snapshot.instances.resize(1);
        snapshot.visibleIndices = {0};
        const std::vector<std::shared_ptr<const AssetPose>> bind{std::make_shared<AssetPose>()};
        const std::vector<MorphGpuMesh> morph(1);
        bool nested = false;
        const auto mesh = [&](std::size_t) -> const LoadedAsset& {
            nested = true;
            reject<std::logic_error>([&] { pass.prepareView(camera, frame); });
            throw std::runtime_error("interrupted lookup");
        };
        const auto pose = [&](std::size_t) { return Pass::Pose{*bind[0], {}}; };
        const rhi::GpuBuffer buffer{};
        reject<std::runtime_error>([&] {
            pass.prepare({snapshot, store, materials, bind, morph, Pass::Lookup<const LoadedAsset&>(mesh),
                          Pass::Lookup<Pass::Pose>(pose)},
                         {0, buffer, buffer, buffer, buffer, nullptr, {}, {}, {}});
        });
        require(nested && pass.draws().empty() && pass.reflections().empty() && !pass.previousValidObjects(),
                "partial motion draw publication");
        pass.abandon(frame);
        require(frame == &*pass.view().committed() && pass.view().lastSubmission() == 3,
                "interrupted pose preserved history");
        pass.clearHistory(frame);
        pass.releaseTarget();
        pass.releaseTarget();
        reject<std::logic_error>([&] { pass.encoder(); });
        require(!pass.target() && !pass.enabled() && !frame && allocator.statistics().liveImages == 2,
                "detach before target release");
    }
    require(!allocator.statistics().liveImages && !allocator.statistics().liveBuffers, "motion ownership");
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
    mesh.animations.clear();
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
    std::map<std::string, std::shared_ptr<const LoadedAsset>> prepared{
        {"motion-fixture/cube.gltf", std::make_shared<const LoadedAsset>(mesh)}};
    context.preparedMeshes = &prepared;
    context.scene.resources.push_back({"cube", "motion-fixture/cube.gltf"});
    for (unsigned i = 0; i < 2; ++i) {
        scene::SceneNodeDesc node;
        node.id = "object-" + std::to_string(i);
        node.resourceId = "cube";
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
        const auto* state = renderer.sceneState();
        auto prepare = [&] {
            renderer.updateFrame(input);
            require(state->temporalFrame != nullptr, "missing prepared view");
        };
        auto cold = [&] {
            require(!state->temporalFrame, "published pointer survived reset");
            prepare();
            require(!state->temporalFrame->previous, "stale camera history");
        };
        prepare();
        renderer.onFrameSubmitted(1);
        const auto* first = state->temporalFrame;
        prepare();
        require(state->temporalFrame->previousSubmission == 1, "camera history not committed");
        renderer.onFrameAbandoned();
        require(state->temporalFrame == first, "cancel did not restore committed camera");
        prepare();
        require(renderer.reuseScene(context), "fixture scene must support reuse");
        cold();
        renderer.onFrameSubmitted(2);
        renderer.onSwapchainRecreate(context);
        cold();
        renderer.onFrameSubmitted(3);
        prepare();
        renderer.onViewportResize(context);
        cold();
        renderer.onFrameAbandoned();
        require(!state->temporalFrame, "abandoned after reset");
        prepare();
        renderer.onFrameSubmitted(4);
        prepare();
        require(state->temporalFrame->previousSubmission == 4, "history after recovery");
        renderer.onUnload(context);
        require(!state->temporalFrame && !backend.allocator().statistics().liveBuffers &&
                    backend.allocator().statistics().liveImages == 2,
                "renderer unload owns the producer only");
    }
    backend.destroyRenderPass(context.sceneRenderPass);
    backend.destroyRenderPass(context.shadowRenderPass);
    require(!backend.allocator().statistics().liveImages, "target not retired");
}
} // namespace
int main(int argc, char** argv) try {
    require(argc == 2, "Expected shaders");
    verifyHistory(argv[1]);
    for (bool indexed : {false, true})
        for (bool compute : {false, true})
            for (bool outlined : {false, true})
                verifyRenderer(argv[1], indexed, compute, outlined);
    std::cout << "8 modes, 3 reset paths, submit, abandon, reentry and target release passed" << std::endl;
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
