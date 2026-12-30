#include "render/scene_passes/SceneDiagnostics.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/GltfLoader.hpp"
#include "render/MotionVectorTarget.hpp"
#include "render/RenderSettings.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/scene_passes/SceneMotionPass.hpp"
#include "render/scene_passes/SceneOcclusionPass.hpp"
#include "render/scene_passes/SceneRadianceSelection.hpp"
#include "rhi/NullRhi.hpp"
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
nlohmann::ordered_json parse(const std::string& fields) {
    const auto result = nlohmann::ordered_json::parse("{" + fields + "\"end\":true}");
    const std::vector<std::string> expected = {"surfaceRadianceSelection",
                                               "surfaceRadianceStatistics",
                                               "uniqueMeshes",
                                               "singlePassOpaquePrepared",
                                               "singlePassOpaqueActive",
                                               "opaqueRadiancePrepared",
                                               "opaqueRadianceActive",
                                               "opaqueRadianceBytes",
                                               "surfaceRadiancePrepared",
                                               "surfaceRadianceBytes",
                                               "surfaceRadianceIdentityVersion",
                                               "shadowHistoryPrepared",
                                               "shadowHistoryBytes",
                                               "shadowHistorySampledRequests",
                                               "shadowHistorySampledEligible",
                                               "shadowHistorySampledHits",
                                               "loadedResourceIdentityEntries",
                                               "sceneTransformCachedNodes",
                                               "sceneTransformReusedWorld",
                                               "sceneTransformLocalEvaluations",
                                               "sceneTransformFallback",
                                               "bindPoseCacheEntries",
                                               "bindPoseCachedCopies",
                                               "bindPoseSharedInstances",
                                               "computeSkinningPreparedDispatches",
                                               "computeSkinningPreparedVertices",
                                               "computeSkinningVertexWords",
                                               "shadowBoundsTilesPerGroup",
                                               "computeSkinningOutputBytes",
                                               "gpuTransparentSortingPrepared",
                                               "gpuTransparentSortingBytes",
                                               "gpuTransparentSortingVertices",
                                               "gpuTransparentSortingFallback",
                                               "defaultIsolationPipelines",
                                               "defaultIsolationSelected",
                                               "defaultIsolationFallback",
                                               "computedMaterialViewPipelines",
                                               "computedMaterialViewFrameEligible",
                                               "computedMaterialViewRequestsTotal",
                                               "computedMaterialViewSelectionsTotal",
                                               "computedMaterialViewFallback",
                                               "conservativeOcclusionPrepared",
                                               "mainDepthSplitRecorded",
                                               "conservativeOcclusionCommands",
                                               "conservativeOcclusionLastZeroCommands",
                                               "conservativeOcclusionFallback",
                                               "staticSkinningReusedInstances",
                                               "staticSkinningReusedVertices",
                                               "motionPreviousValidObjects",
                                               "motionOutputActive",
                                               "motionDescriptorWrites",
                                               "motionDescriptorReuses",
                                               "temporalMaterialSamples",
                                               "reflectionSurfaceSnapshot",
                                               "screenReflectionComputePrepared",
                                               "screenReflectionAlgorithmRequested",
                                               "screenReflectionAlgorithm",
                                               "screenReflectionProducer",
                                               "screenReflectionFallback",
                                               "screenReflectionComputeActive",
                                               "screenReflectionTemporalPrepared",
                                               "screenReflectionTemporalActive",
                                               "screenReflectionTemporalPreparation",
                                               "screenReflectionHistoryValid",
                                               "screenReflectionHistorySubmission",
                                               "screenReflectionHistoryInputSubmission",
                                               "screenReflectionMotionUvOffset",
                                               "screenReflectionOwnsMotion",
                                               "screenReflectionMotionBytes",
                                               "screenReflectionReprojectionBytes",
                                               "screenReflectionPreparation",
                                               "screenReflectionLevels",
                                               "screenReflectionWidth",
                                               "screenReflectionHeight",
                                               "screenReflectionImageBudgetBytes",
                                               "ordinaryOpaquePipelineCount",
                                               "materialClassPipelineCount",
                                               "materialClassFeatureSpecializations",
                                               "ordinaryOpaqueSnapshotPipelineCount",
                                               "irradianceResourceKind",
                                               "irradianceQueryScope",
                                               "irradianceQuery",
                                               "pixelIntegralPipelineCount",
                                               "temporalSamplingPattern",
                                               "motionResponseEncoding",
                                               "temporalViewSubmission",
                                               "temporalCameraStateValid",
                                               "temporalViewSampleIndex",
                                               "materialSurfaceProfileLayoutVersion",
                                               "materialCoverageSources",
                                               "nprRampCompositions",
                                               "materialLightingReceivers",
                                               "materialDisplayTransforms",
                                               "materialRadianceScales",
                                               "outlineProjectionLayoutVersion",
                                               "snapshotRasterizationSamples",
                                               "snapshotMultisampleBytes",
                                               "snapshotMultisampleAllocatedBytes",
                                               "snapshotMultisampleReusedBytes",
                                               "outlineMaskSamples",
                                               "outlineProjectionBytes",
                                               "outlineProjectionMaterials",
                                               "outlineProjectionCoordinates",
                                               "instanceDataLayoutVersion",
                                               "cascadeProjectionLayoutVersion",
                                               "cascadeCasterDistance",
                                               "cascadeSplitDistances",
                                               "cameraUniformBytes",
                                               "uniformBlockBytes",
                                               "referenceCameraPrograms",
                                               "referenceCameraEnabled",
                                               "referenceCameraLayoutVersion",
                                               "referenceCameraConservativeRetention",
                                               "unlitFrameLayoutVersion",
                                               "viewFogEnabled",
                                               "viewFogAnalyticEnabled",
                                               "viewFogGeneratedHeightEnabled",
                                               "viewFogGeneratedHeightDimensions",
                                               "viewFogGeneratedHeightFarViewDepth",
                                               "viewFogFrameBytes",
                                               "viewFogMatch",
                                               "viewFogFrameLayoutVersion",
                                               "objectShadowLayoutVersion",
                                               "objectShadowPrepared",
                                               "objectShadowExactDepthBias",
                                               "objectShadowPages",
                                               "objectShadowDepthBytes",
                                               "materialTextureBindingLayoutVersion",
                                               "sharedMaterialTextureSlots",
                                               "lightBufferLayoutVersion",
                                               "faceSdfTextures",
                                               "showcasePlatformPrepared",
                                               "sceneTriangles",
                                               "skinnedVertices",
                                               "transparentTriangles",
                                               "jointCapacity",
                                               "vertexCapacity",
                                               "materialPixelPayloads",
                                               "materialTextureCache",
                                               "sceneLoad",
                                               "animationIndex",
                                               "animation",
                                               "end"};
    std::vector<std::string> keys;
    for (auto it = result.begin(); it != result.end(); ++it)
        keys.push_back(it.key());
    require(keys == expected && fields.find("  \"surfaceRadianceSelection\": ") == 0 &&
                fields.substr(fields.size() - 2) == ",\n",
            "manifest field order and separators");
    return result;
}
using Report = SceneDiagnostics;
void verifyHud() {
    LoadedAsset asset;
    const auto hud = [&](float time, bool playing) {
        std::ostringstream out;
        Report::appendHudText(out, {asset, 0, time, playing});
        require(out.precision() == 2 && (out.flags() & std::ios::floatfield) == std::ios::fixed,
                "HUD stream flags");
        return out.str();
    };
    require(hud(10, true) == "ANIM : NONE  0.00/0.00 S  PLAYING\nMAT V1: SKIN 0 FACE 0 HAIR 0 FABRIC 0 METAL "
                             "0 EYE 0 OVERLAY 0\n",
            "empty HUD");
    auto& clip = asset.animations.emplace_back();
    clip.startTime = 3;
    clip.endTime = 2;
    asset.materials.resize(1);
    asset.materials.front().materialClass = AssetMaterialClass::Face;
    require(hud(-1, false) == "ANIM : UNNAMED  0.00/0.00 S  PAUSED\nMAT V1: SKIN 0 FACE 1 HAIR 0 FABRIC 0 "
                              "METAL 0 EYE 0 OVERLAY 0\n",
            "no hair profile");
    clip.name = "turn";
    clip.endTime = 5;
    for (unsigned i = 0; i < 10; ++i)
        asset.materials.emplace_back().materialClass = static_cast<AssetMaterialClass>(i);
    asset.materials[3].styleParameters = {.5F, 9, .25F, .75F};
    asset.materials[4].styleParameters = {1.5F, 8, 1.25F, 1.75F};
    require(hud(4.5F, true) ==
                "ANIM : turn  0.50/2.00 S  PLAYING\nMAT V1: SKIN 1 FACE 2 HAIR 1 FABRIC 1 METAL 1 EYE 1 "
                "OVERLAY 1\nMAT PARAM: FACE T0.50 S0.25 R0.75 | HAIR T1.50 S1.25 R1.75\n",
            "last face, hair and loop time");
    require(hud(-1, false).find("ANIM : turn  0.00/2.00 S  PAUSED\n") == 0, "negative playhead");
}
void verifyManifest() {
    LoadedAsset primary, extra;
    primary.indices.resize(3);
    primary.materials.resize(1);
    const std::string label = "a\"\\z-\xE6\x9D\x90";
    primary.animations.resize(2);
    primary.animations.back().name = label;
    extra.indices.resize(9);
    extra.hasSkin = true;
    extra.vertices.resize(7);
    extra.materials.resize(2);
    auto& detail = extra.materials.back();
    detail.name = label;
    detail.alphaMode = AssetAlphaMode::Blend;
    detail.radianceScale = 0.5F;
    detail.coverageTexture.present = true;
    detail.nprDiffuse.present = true;
    detail.nprDiffuse.rampComposition = NprRampComposition::ViewFacingMask;
    detail.environmentLighting.fittedSpecular = true;
    detail.displayTransform = MaterialDisplayTransform::Linear;
    extra.primitives.resize(2);
    extra.primitives[0].materialIndex = 1;
    extra.primitives[0].indexCount = 6;
    extra.primitives[1].materialIndex = 0;
    extra.primitives[1].indexCount = 3;
    extra.materials[0].alphaMode = AssetAlphaMode::Blend;
    extra.materials[0].unlitTextureLayers.present = true;
    extra.materials[0].unlitTextureLayers.submission = UnlitTextureLayers::Submission::OpaqueOverlay;
    const std::vector<Report::Mesh> meshes{{extra, 1}};
    std::vector<scene::SceneInstance> instances(1);
    scene::SceneInstance frozen;
    frozen.meshKey = 1;
    SceneInstanceSnapshot snapshot;
    snapshot.instances = {frozen};
    snapshot.visibleIndices = {0};
    snapshot.transparentOffsets = {0};
    SceneRadianceSelection selection;
    SceneOcclusionPass occlusion;
    SceneMaterialSampling sampling;
    SceneMaterialTable table;
    SceneMotionPass motion;
    IrradianceQueryParameters query;
    query.normalOffset = .123456789F;
    ViewFogBinding fog;
    const Report::Lighting light{nullptr, selection, 32, true, false, false, false, 0, nullptr, 101, 92, 83};
    const Report::GeometryStats stats{2, {}, 3, 4, 5, 6, 7, 8, 9, 10, 11, true, 12, 13, label, 14, 15};
    const Report::Frame frame{1, occlusion, motion, false, sampling, 0, query, false, false, false};
    const Report::Reflection reflection{true,   true,
                                        true,   true,
                                        true,   ScreenSpaceReflectionAlgorithm::Linear,
                                        "test", label + "\n",
                                        true,   true,
                                        label,  19,
                                        18,     {.5F, -.5F},
                                        false,  17,
                                        label,  2,
                                        9,      8,
                                        512};
    const Report::Raster raster{
        nullptr, 1,     nullptr, 1.25F, {.625F, 1.25F, 0, 0}, 123, {{"ViewUniforms", 144}}, true, true, true, fog, false, FogViewMatch::Disabled,
        true,    false, 2097152U, false};
    const Report::LoadTimings times{1, 2, 3, 4, 5, 6, 7, 8.25};
    const Report::Materials materials{table, nullptr, times, 1234, 1};
    auto render = [&](const SceneInstanceSnapshot* selected) {
        std::ostringstream out;
        out << std::fixed << std::setprecision(3);
        Report::appendCaptureManifestFields(out, {primary, meshes, instances, selected}, light, stats, frame,
                                            reflection, raster, materials, 1);
        require(out.precision() == 3 && (out.flags() & std::ios::floatfield) == std::ios::fixed,
                "manifest stream flags");
        const auto raw = out.str();
        require(raw.find("\"normalOffset\":0.123456791") != std::string::npos &&
                    raw.find("\"pipelinesMs\": 8.250") != std::string::npos,
                "query precision and restoration");
        return parse(raw);
    };
    const auto live = render(nullptr);
    require(live.at("snapshotMultisampleReusedBytes") == 0, "Unbound snapshot cannot report reused image bytes");
    require(live["cascadeSplitDistances"] == nlohmann::ordered_json::array({.625, 1.25, 0, 0}),
            "Preserve actual cascade distances and unused slots");
    require(live["objectShadowDepthBytes"] == 2097152U, "Preserve actual object atlas depth storage");
    require(live["sceneTriangles"] == 1 && live["skinnedVertices"] == 0 && live["transparentTriangles"] == 0,
            "live fallback");
    const auto frozenView = render(&snapshot);
    require(frozenView["sceneTriangles"] == 3 && frozenView["skinnedVertices"] == 7 &&
                frozenView["transparentTriangles"] == 2,
            "snapshot geometry and opaque overlay");
    for (auto key : {"materialCoverageSources", "nprRampCompositions", "materialLightingReceivers",
                     "materialDisplayTransforms", "materialRadianceScales"}) {
        const auto& entries = frozenView.at(key);
        require(entries.size() == 1 && entries.at(0).at("materialIndex") == 2 &&
                    entries.at(0).at("name") == label,
                "mesh material offsets and defaults");
    }
    require(frozenView["animationIndex"] == 1 && frozenView["animation"] == label &&
                frozenView["screenReflectionFallback"] == label + "\n" &&
                frozenView["gpuTransparentSortingFallback"] == label,
            "quoted names and JSON fallback");
    require(frozenView["surfaceRadianceStatistics"]["sampleSpacing"] == 32 &&
                frozenView["screenReflectionAlgorithm"] == "projected" &&
                frozenView["screenReflectionHistoryInputSubmission"] == 18 &&
                frozenView["materialTextureCache"]["requests"] == 0 &&
                frozenView["materialTextureCache"]["sealed"] == false,
            "slot values and empty cache");
    require(frozenView == render(&snapshot), "repeat report");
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
    material.name = "quoted\\name\"";
    material.radianceScale = 0.75F;
    std::map<std::string, std::shared_ptr<const LoadedAsset>> prepared{
        {"diagnostics-fixture/cube.gltf", std::make_shared<const LoadedAsset>(mesh)}};
    context.preparedMeshes = &prepared;
    context.scene.resources.push_back({"cube", "diagnostics-fixture/cube.gltf"});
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
        renderer.updateFrame(input);
        std::ostringstream hud, manifest;
        renderer.appendHudText(hud);
        manifest << std::fixed << std::setprecision(6);
        renderer.appendCaptureManifestFields(manifest);
        const auto fields = manifest.str();
        const std::string submissions = "  \"shadowSubmissions\": ";
        const auto separator = fields.find(",\n");
        require(fields.compare(0, submissions.size(), submissions) == 0 && separator != std::string::npos,
                "renderer diagnostics must start with shadow submissions");
        const auto shadows = nlohmann::json::parse(fields.substr(submissions.size(), separator - submissions.size()));
        require(shadows.size() == 2 && shadows.at("overflowFrames") == 0 &&
                    shadows.at("runs") == nlohmann::json::array(),
                "a fresh renderer must have no submitted or dropped shadow runs");
        const auto counters = separator + 2;
        const std::string reuse =
            "  \"staticOpaqueHits\": 0,\n"
            "  \"staticShadowHits\": 0,\n";
        require(fields.compare(counters, reuse.size(), reuse) == 0,
                "fresh renderer must report both reuse counters in order and at zero");
        const auto values = parse(fields.substr(counters + reuse.size()));
        require(hud.str().find("ANIM : NONE  0.00/0.00 S  ") == 0 && values.at("animation") == "" &&
                    values.at("animationIndex") == 0,
                "no animation");
        require(values.at("materialRadianceScales").at(0).at("name") == material.name &&
                    values.at("sceneTriangles") == 2 * mesh.indices.size() / 3,
                "renderer material and instances");
        renderer.onFrameAbandoned();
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
    verifyHud();
    verifyManifest();
    for (bool indexed : {false, true})
        for (bool compute : {false, true})
            for (bool outlined : {false, true})
                verifyRenderer(argv[1], indexed, compute, outlined);
    return 0;
} catch (const std::exception& ex) {
    std::cerr << ex.what() << std::endl;
    return 1;
}
