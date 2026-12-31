#include "scenes/CharacterSceneRenderer.hpp"
#include "render/RenderSettings.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/PlanarReflector.hpp"
#include "SkyMaterialFixture.hpp"
#include "scenes/mesh/MeshSurfaceGraph.hpp"
#include "scenes/mesh/MeshFeatureSelection.hpp"
#include "scenes/mesh/MeshFramePlan.hpp"
#include "scenes/mesh/MeshUniformBuffers.hpp"
#include "render/UniversalFrameData.hpp"
#include "assets/GltfLoader.hpp"
#include <map>
#include "runtime/CameraTargetViews.hpp"
#include "rhi/NullRhi.hpp"
#include "../support/Check.hpp"

#include <algorithm>
#include <filesystem>
#include <cstring>
#include <set>
#include <iostream>
#include <limits>

using namespace azurerender;
namespace {

void checkFramePlan() {
    struct Probe final : IExecutableRenderFeature {
        explicit Probe(unsigned& time) : order(time) {}
        std::string_view name() const noexcept override { return "probe"; }
        void attach(const RenderContext&) override {}
        void prepare(const SceneFrameData&) override { prepared = ++order; }
        void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                           RenderGraphBlackboard&) override {}
        void onFrameSubmitted(std::uint64_t id) noexcept override { submitted = id; }
        void onFrameAbandoned() noexcept override { ++cancelled; }
        void detach(const RenderContext&) noexcept override {}
        unsigned& order;
        unsigned prepared = 0, cancelled = 0;
        std::uint64_t submitted = 0;
    };
    unsigned tick = 0;
    Probe geometry(tick), mirror(tick), surface(tick), mask(tick);
    mesh::MeshFramePlan plan;
    plan.add(geometry, mesh::MeshPrepare::Instances);
    plan.add(mask, mesh::MeshPrepare::SceneState);
    plan.add(mirror, mesh::MeshPrepare::Snapshot, mesh::MeshHistory::Motion);
    plan.add(surface, mesh::MeshPrepare::Instances);
    bool duplicate = false;
    try { plan.add(mask, mesh::MeshPrepare::Instances); }
    catch (const std::logic_error&) { duplicate = true; }
    AZURE_TEST_CHECK(duplicate && plan.features().size() == 4 && plan.features().back() == &surface);
    SceneFrameData frame{};
    const auto prepare = [&] {
        for (auto phase : {mesh::MeshPrepare::Instances, mesh::MeshPrepare::SceneState, mesh::MeshPrepare::Snapshot})
            plan.prepare(phase, frame);
    };
    prepare();
    AZURE_TEST_CHECK(geometry.prepared == 1 && surface.prepared == 2 && mask.prepared == 3 && mirror.prepared == 4);
    plan.submitted(7, false);
    AZURE_TEST_CHECK(geometry.submitted == 7 && surface.submitted == 7 && mask.submitted == 7);
    AZURE_TEST_CHECK(mirror.submitted == 0 && mirror.cancelled == 1);
    prepare();
    plan.abandoned();
    AZURE_TEST_CHECK(geometry.cancelled == 1 && mask.cancelled == 1 && surface.cancelled == 1 && mirror.cancelled == 2);
    prepare();
    plan.submitted(8, true);
    AZURE_TEST_CHECK(mirror.submitted == 8 && surface.submitted == 8 && tick == 12);
}

unsigned resolutions = 0;
void dispatch(FeatureCameraStack& stack) {
    AZURE_TEST_CHECK(stack.base.view.position[2] == 5 && stack.base.view.projectionOffsetX == .1F);
    AZURE_TEST_CHECK(stack.targets.size() == 1 && stack.targets[0].id == "planar.wall");
    CameraTargetViews::resolveFeatureCameras(stack);
    ++resolutions;
}

void checkProfile(RenderContext context, SceneFrameData frame, const RendererProfile& profile,
                  AssetAlphaMode mode = AssetAlphaMode::Opaque) {
    CharacterSceneRenderer renderer;
    RenderSettings settings = *context.renderSettings;
    context.rendererProfile = &profile;
    context.renderSettings = frame.renderSettings = &settings;
    frame.currentFrame = context.currentFrame = 0;
    const auto path = (std::filesystem::path(AZURERENDER_TEST_SOURCE_DIR) /
                       "assets_public/scene_inspector/assets/cube.gltf").generic_string();
    context.scene.resources = {{"cube", path}};
    auto cube = std::make_shared<LoadedAsset>(loadGltfAsset(path));
    for (auto& material : cube->materials) material.alphaMode = mode;
    std::map<std::string, std::shared_ptr<const LoadedAsset>> meshes{{path, cube}};
    context.preparedMeshes = &meshes;
    if (profile.depthOnly() && mode == AssetAlphaMode::Opaque) {
        context.backgroundPipelinePreparation = true;
        CharacterSceneRenderer canceled;
        AZURE_TEST_CHECK(!canceled.prepareLoad(context, 0));
        AZURE_TEST_CHECK(!canceled.reuseScene(context));
        canceled.onUnload(context);
        AZURE_TEST_CHECK(!canceled.reuseScene(context));
        const auto live = context.allocator->statistics();
        AZURE_TEST_CHECK(!live.liveImages && !live.liveBuffers);
        AZURE_TEST_CHECK(!renderer.prepareLoad(context, 0));
        context.preparedMeshes = nullptr;
        context.renderSettings = nullptr;
        renderer.onLoad(context);
        AZURE_TEST_CHECK(!renderer.reuseScene(context));
        context.renderSettings = &settings;
    } else {
        renderer.onLoad(context);
    }
    const auto* features = renderer.sceneFeatures();
    AZURE_TEST_CHECK(features && features->size() == profile.features.size());
    for (auto* feature : *features) AZURE_TEST_CHECK(feature && profile.enables(feature->name()));

    const bool depth = profile.depthOnly();
    if (depth && mode == AssetAlphaMode::Opaque) {
        auto badFrame = frame;
        badFrame.timeSeconds = std::numeric_limits<double>::infinity();
        bool refused = false;
        try { renderer.updateFrame(badFrame); }
        catch (const std::invalid_argument&) { refused = true; }
        AZURE_TEST_CHECK(refused);
        renderer.onFrameAbandoned();
    }
    for (unsigned slot = 0; slot < 2; ++slot) {
        if (slot) {
            context.renderExtent.width = frame.swapchainWidth = 192;
            renderer.onViewportResize(context);
        }
        frame.currentFrame = context.currentFrame = slot;
        // Switching the script settings must not re-enable a removed producer.
        settings.silhouetteOutlineEnabled = true;
        settings.screenSpaceReflection.enabled = true;
        renderer.updateFrame(frame);
        RenderGraph graph;
        RenderGraphBlackboard board;
        SceneGraphResources resources{graph.addResource("color"), graph.addResource("depth"),
                                      graph.addResource("normal"), graph.addResource("shadow")};
        renderer.registerViewPasses(graph, resources, context, board);
        std::string error;
        if (!graph.compile(error)) throw std::runtime_error(error);
        const auto& geometry = *board.require(characterGeometry).instances;
        AZURE_TEST_CHECK(geometry.frameIndex == slot);
        AZURE_TEST_CHECK(geometry.draw.width == context.renderExtent.width);
        AZURE_TEST_CHECK(geometry.settings.screenSpaceReflection.enabled == profile.enables("reflections"));
        AZURE_TEST_CHECK(geometry.settings.silhouetteOutlineEnabled == profile.enables("outline-post"));
        AZURE_TEST_CHECK(settings.silhouetteOutlineEnabled && settings.screenSpaceReflection.enabled);
        AZURE_TEST_CHECK(bool(board.find(characterShadow)) == profile.enables("shadows"));
        AZURE_TEST_CHECK(bool(board.find(characterOutline)) == profile.enables("outline-post"));
        AZURE_TEST_CHECK(bool(board.find(planarCamera)) == profile.enables("reflections"));
        AZURE_TEST_CHECK(bool(board.find(characterReflection)) == profile.enables("reflections"));
        AZURE_TEST_CHECK(bool(board.find(meshSurfaceSnapshot)) == !depth);
        AZURE_TEST_CHECK(bool(board.find(universal::opaqueColor)) == !depth);
        AZURE_TEST_CHECK(bool(board.find(sceneBuffers)) == !depth);
        const auto& passes = graph.passes();
        const auto find = [&](std::string_view name) {
            return std::find_if(passes.begin(), passes.end(), [&](const auto& p) { return p.name == name; });
        };
        AZURE_TEST_CHECK((find("character-main") == passes.end()) == depth);
        AZURE_TEST_CHECK((find("character-opaque-depth") == passes.end()) == depth);
        const auto it = find("mesh-depth-only");
        AZURE_TEST_CHECK((it != passes.end()) == depth);
        if (depth) {
            rhi::NullCommandRecorder recorder;
            it->recordCommands(recorder);
            const auto draws = std::count_if(recorder.calls.begin(), recorder.calls.end(),
                                             [](const auto& call) { return call.name == "drawIndexed"; });
            AZURE_TEST_CHECK((draws > 0) == (mode != AssetAlphaMode::Blend));
        }
        renderer.onFrameSubmitted(slot + 1);
    }
    auto invalid = depth ? RendererProfile::named("standard-3d") : RendererProfile::named("depth-only");
    context.rendererProfile = &invalid;
    bool rejected = false;
    try { renderer.onSwapchainRecreate(context); }
    catch (const std::invalid_argument&) { rejected = true; }
    AZURE_TEST_CHECK(rejected);
    context.rendererProfile = &profile;
    const auto selected = *features;
    renderer.onSwapchainRecreate(context);
    AZURE_TEST_CHECK(*renderer.sceneFeatures() == selected);
    frame.currentFrame = context.currentFrame = 0;
    renderer.updateFrame(frame);
    renderer.onFrameAbandoned();
    renderer.onUnload(context);
    AZURE_TEST_CHECK(renderer.sceneFeatures()->empty());
    const auto stats = context.allocator->statistics();
    AZURE_TEST_CHECK(!stats.liveImages && !stats.liveBuffers);
}

void frameBytes() {
    rhi::NullRhi gpu;
    rhi::NullGpuAllocator memory;
    std::map<VkBuffer, std::vector<std::byte>> flushes;
    bool failFlush = false;
    memory.onFlush = [&](const auto& buffer, VkDeviceSize offset, VkDeviceSize size) {
        AZURE_TEST_CHECK(!offset && buffer.mapped && size == buffer.size);
        const auto* begin = static_cast<const std::byte*>(buffer.mapped);
        flushes[buffer.buffer].assign(begin, begin + size);
        if (failFlush) throw std::runtime_error("Simulated frame buffer flush failure");
    };
    mesh::MeshUniformBuffers uniforms;
    uniforms.create(gpu, memory, true);
    const auto& writes = gpu.descriptorBufferWrites;
    std::set<VkBuffer> handles;
    AZURE_TEST_CHECK(writes.size() == 20);
    for (const auto& w : writes) {
        AZURE_TEST_CHECK(w.buffer && w.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
        AZURE_TEST_CHECK(handles.insert(w.buffer).second);
    }
    const auto checkBlock = [&](VkDescriptorSet set, unsigned binding, const auto& expected) {
        const auto it = std::find_if(writes.begin(), writes.end(), [&](const auto& w) {
            return w.set == set && w.binding == binding;
        });
        AZURE_TEST_CHECK(it != writes.end() && it->range == sizeof(expected));
        const auto& bytes = flushes.at(it->buffer);
        AZURE_TEST_CHECK(bytes.size() == sizeof(expected));
        AZURE_TEST_CHECK(std::memcmp(bytes.data(), &expected, bytes.size()) == 0);
    };
    mesh::FrameUniformValues sample{};
    sample.lighting.mainLightDirection[2] = -1.F;
    sample.face.faceSdfParameters[1] = .4F;
    sample.sky.skyParameters[0] = 10.F;
    sample.ssr.screenReflectionTrace[0] = 12.F;
    sample.surface.unlitGrade[0] = .75F;
    sample.skyDetail.incident[3] = 5.F;
    SceneReferenceObjectShadowRasterArray pages{};
    pages.front().absoluteOrigin[0] = -6.F;
    pages.back().absoluteOrigin[3] = 1.F;
    uniforms.upload(0, sample, 3.F);
    uniforms.uploadObjectPages(0, pages);
    uniforms.uploadObjectPages(1, {});
    uniforms.upload(1, {}, 9.F);
    // The opposite write orders must leave both the sky tail and shadow
    // pages intact. Updating a second frame must not change the first.
    const auto a = uniforms.sets(0), b = uniforms.sets(1);
    auto camera = sample.view;
    camera.cameraForward[3] = 3.F;
    checkBlock(a.view, 0, camera);
    checkBlock(a.view, 1, sample.lighting);
    checkBlock(a.features, 0, sample.face);
    checkBlock(a.features, 1, sample.planar);
    checkBlock(a.features, 2, sample.sky);
    checkBlock(a.features, 3, sample.referenceCamera);
    checkBlock(a.features, 4, sample.ssr);
    checkBlock(a.features, 5, sample.surface);
    checkBlock(a.features, 6, sample.skyDetail);
    checkBlock(a.features, 7, pages);
    camera.cameraForward[3] = 9.F;
    checkBlock(b.view, 0, camera);
    checkBlock(b.features, 6, SkyDetailUniform{});
    checkBlock(b.features, 7, SceneReferenceObjectShadowRasterArray{});
    AZURE_TEST_CHECK(flushes.size() == handles.size());
    flushes.clear();
    uniforms.upload(0, sample, 3.F);
    uniforms.uploadObjectPages(0, pages);
    uniforms.upload(1, {}, 9.F);
    AZURE_TEST_CHECK(flushes.empty());
    uniforms.upload(0, sample, 11.F);
    camera.cameraForward[3] = 11.F;
    AZURE_TEST_CHECK(flushes.size() == 1);
    checkBlock(a.view, 0, camera);
    flushes.clear();
    sample.face.faceSdfParameters[1] = .25F;
    uniforms.upload(0, sample, 11.F);
    AZURE_TEST_CHECK(flushes.size() == 1);
    checkBlock(a.features, 0, sample.face);
    // A failed memcpy/flush pair invalidates its own slot. The next
    // frame can safely restore the old inputs even if the new ones failed.
    failFlush = true;
    int caught = 0;
    try { uniforms.upload(1, sample, 10.F); }
    catch (const std::runtime_error&) { ++caught; }
    try { uniforms.uploadObjectPages(1, pages); }
    catch (const std::runtime_error&) { ++caught; }
    AZURE_TEST_CHECK(caught == 2);
    failFlush = false;
    flushes.clear();
    uniforms.upload(0, sample, 11.F);
    uniforms.uploadObjectPages(0, pages);
    AZURE_TEST_CHECK(flushes.empty());
    uniforms.upload(1, {}, 9.F);
    uniforms.uploadObjectPages(1, {});
    AZURE_TEST_CHECK(flushes.size() == handles.size() / 2);
    camera.cameraForward[3] = 9.F;
    checkBlock(b.view, 0, camera);
    checkBlock(b.features, 7, SceneReferenceObjectShadowRasterArray{});
    uniforms.reset();
    AZURE_TEST_CHECK(!memory.statistics().liveBuffers);
}

void frameBindings() {
    rhi::NullRhi gpu;
    rhi::NullGpuAllocator memory;
    mesh::MeshUniformBuffers uniforms;
    // Faults before / between / inside the two groups must all be recoverable.
    for (int fail : {0, 3, 4, 19}) {
        memory.allocationFailureAfter = fail;
        bool rejected = false;
        try { uniforms.create(gpu, memory, false); }
        catch (const std::bad_alloc&) { rejected = true; }
        AZURE_TEST_CHECK(rejected && !memory.statistics().liveBuffers);
    }
    memory.allocationFailureAfter = -1;
    uniforms.create(gpu, memory, false);
    const auto first = uniforms.sets(0);
    const auto second = uniforms.sets(1);
    AZURE_TEST_CHECK(first.view && first.features && first.features != first.view);
    AZURE_TEST_CHECK(second.view && second.features && second.features != first.features && second.view != first.view);
    const auto& stats = memory.statistics();
    AZURE_TEST_CHECK(stats.liveBuffers == 20 && stats.liveBufferBytes == 2 * (880 + 176 + 1024));
    mesh::FrameUniformValues values{};
    values.view.cameraForward = {0.F, 0.F, -1.F, 0.F};
    uniforms.upload(0, values, 3.F);
    uniforms.upload(1, values, 9.F);
    AZURE_TEST_CHECK(values.view.cameraForward[3] == 0.F);
    bool rejected = false;
    try { uniforms.uploadObjectPages(0, {}); }
    catch (const std::logic_error&) { rejected = true; }
    AZURE_TEST_CHECK(rejected);
    uniforms.reset();
    uniforms.create(gpu, memory, true);
    uniforms.uploadObjectPages(1, {});
    uniforms.reset();
    uniforms.reset();
    AZURE_TEST_CHECK(!stats.liveBufferBytes && !stats.liveBuffers);
    const auto calls = [&](std::string_view name) {
        return std::count_if(gpu.calls.begin(), gpu.calls.end(), [&](const auto& call) { return call.name == name; });
    };
    AZURE_TEST_CHECK(calls("createDescriptorSetLayout") == calls("destroyDescriptorSetLayout"));
    AZURE_TEST_CHECK(calls("createDescriptorPool") == calls("destroyDescriptorPool"));
}

void exercise(const char* shaders) {
    frameBindings();
    frameBytes();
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
    settings.sky.material = test::skyFixture(assets, 0);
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
        auto nextSky = std::make_shared<SkyMaterial>(*settings.sky.material);
        nextSky->clouds.coverage = enabled ? 2.F : 0.F;
        settings.sky.material = nextSky;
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
    const auto hasBounds = [](const RenderGraph& graph) {
        const auto& passes = graph.passes();
        return std::any_of(passes.begin(), passes.end(),
                           [](const auto& pass) { return pass.name == "shadow-tile-bounds"; });
    };
    const auto active = record(0, true);
    settings.shadow.filter = MainLightShadowFilter::Nearest;
    auto clear = record(1, false);
    AZURE_TEST_CHECK(resolutions == 1);
    checkDraws(active, true);
    checkDraws(clear, false);
    AZURE_TEST_CHECK(hasBounds(active) && !hasBounds(clear));
    settings.shadow.filter = MainLightShadowFilter::ContactHardening;
    auto restored = record(1, true);
    AZURE_TEST_CHECK(hasBounds(restored));
    checkDraws(restored, true);
    settings.shadow.filter.reset();
    AZURE_TEST_CHECK(resolutions == 2);
    renderer.onUnload(context);
    const auto& depth = RendererProfile::named("depth-only");
    for (const auto mode : {AssetAlphaMode::Mask, AssetAlphaMode::Opaque, AssetAlphaMode::Blend})
        checkProfile(context, frame, depth, mode);
    checkProfile(context, frame, {"solid", {"skinning-culling", "opaque-transparent"}});
    checkProfile(context, frame, {"mirror", {"skinning-culling", "opaque-transparent", "reflections"}});
    checkProfile(context, frame, {"ink", {"skinning-culling", "opaque-transparent", "outline-post", "shadows"}});
    for (const RendererProfile& invalid : std::vector<RendererProfile>{
             {"missing-geometry", {"opaque-transparent"}}, {"missing-output", {"skinning-culling"}},
             {"conflicting-output", {"skinning-culling", "opaque-transparent", "depth-only"}},
             {"depth-reflection", {"skinning-culling", "depth-only", "reflections"}}}) {
        bool rejected = false;
        try { mesh::MeshFeatureSelection::from(&invalid); }
        catch (const std::invalid_argument&) { rejected = true; }
        AZURE_TEST_CHECK(rejected);
    }
    const auto stats = backend.allocator().statistics();
    AZURE_TEST_CHECK(!stats.liveImages && !stats.liveBuffers);
}
} // namespace

int main(int argc, char** argv) try {
    AZURE_TEST_CHECK(argc == 2);
    checkFramePlan();
    exercise(argv[1]);
    std::cout << "Planar target camera and frozen frame checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
