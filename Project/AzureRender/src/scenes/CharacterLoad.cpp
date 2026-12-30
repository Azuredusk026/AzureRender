#include "scenes/mesh/MeshAssetLoader.hpp"
#include "render/MorphGpuData.hpp"
#include "render/ReferenceRasterProjection.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "scenes/mesh/MeshPrograms.hpp"
#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "assets/GltfSceneImageCache.hpp"
#include "assets/MaterialPixelStorage.hpp"
#include "assets/SceneMaterialCache.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/IrradianceResource.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/ResourceAccessProfile.hpp"
#include "render/scene_passes/SceneDescriptorCapacity.hpp"
#include "render/SceneViewPreparation.hpp"
#include "resources/BinaryFile.hpp"
#include "scenes/CharacterProgramOptions.hpp"
#include "scenes/SceneMeshPreparation.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {

namespace {

template <typename Action> void runLoadPhase(const char* name, Action&& action) {
    auto& log = RuntimeDiagnostics::instance();
    const std::string label = std::string("Scene load phase ") + name;
    log.info("render", label + " begin");
    const auto start = std::chrono::steady_clock::now();
    const auto elapsed = [&] {
        return std::to_string(
                   std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()) +
               " ms";
    };
    try {
        action();
    } catch (...) {
        log.warning("render", label + " failed after " + elapsed());
        throw;
    }
    log.info("render", label + " complete: " + elapsed());
}
} // namespace

void mesh::MeshAssetLoader::initializeLoad(const RenderContext& context, bool blocking) {
    data_.view.transforms.clear();
    const auto prepareStart = std::chrono::steady_clock::now();
    loadTimings_ = {};
    decodedMaterialPixelBytes_ = 0;
    data_.view.features = mesh::MeshFeatureSelection::from(context.rendererProfile);
    features_.select(data_.view.features);
    bindLoadContext(context);
    if (context.scene.resources.empty()) throw std::runtime_error("Scene must reference at least one asset");
    data_.view.scene = context.scene;
    data_.view.worldCoordinates = context.sceneWorldCoordinates;
    const scene::ResourceLayout layout(data_.view.scene);
    if (layout.paths.size() > UINT32_MAX) throw std::overflow_error("Too many distinct meshes");
    data_.inventory.meshes.resize(layout.paths.size());
    data_.inventory.loadedResourceMeshKeys = layout.identities;
    SceneMaterialCache localMaterials(*data_.inventory.pixels);
    auto* preparation = context.sceneViewPreparation;
    auto& sceneMaterials = preparation ? preparation->materials() : localMaterials;
    const auto initialMaterialHits = sceneMaterials.hits;
    const auto predecodedProfiles = prepareMeshes(context, layout, sceneMaterials, blocking);
    if (data_.view.features.outline && features_.outline.configureProjection())
        enqueueLoad("outline projection", loadTimings_.materialUploadMs,
                    [this, limit = context.descriptorLimits.maxStorageBufferRange] {
                        features_.outline.uploadProjection(limit);
                    });
    configureMaterialAccess(context);
    queueViewResources(context);
    loadTimings_.cpuPrepareMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - prepareStart).count();
    RuntimeDiagnostics::instance().info(
        "render", "Scene load CPU preparation: " + std::to_string(loadTimings_.cpuPrepareMs) +
                      " ms, materialPixelBytes=" + std::to_string(decodedMaterialPixelBytes_) +
                      ", reusedProfiles=" + std::to_string(sceneMaterials.hits - initialMaterialHits) +
                      ", predecodedProfiles=" + std::to_string(predecodedProfiles));
}

void mesh::MeshAssetLoader::bindLoadContext(const RenderContext& context) {
    if (context.shadowCascadeCount != 0 && context.shadowCascadeCount != 2 &&
        context.shadowCascadeCount != mesh::kShadowCascadeCount)
        throw std::invalid_argument("Unsupported main light cascade count");
    data_.shadows.activeShadowCascades = data_.view.features.shadows ? context.shadowCascadeCount : 0;
    data_.shadows.cascadeSplits = {};
    data_.shadows.filter = context.mainLightShadowFilter;
    data_.shadows.cascadeResolution = context.shadowMapSize / 2;
    data_.device = context.deviceContext();
    if (data_.device.allocator == nullptr) {
        throw std::runtime_error("RenderContext must carry the engine GPU allocator");
    }
    if (data_.device.rhi == nullptr) {
        throw std::runtime_error("RenderContext must carry the engine RHI");
    }

    if (!context.renderSettings) throw std::invalid_argument("Scene load requires render settings");
    auto* preparation = context.sceneViewPreparation;
    data_.inventory.materials.initialize(
        preparation ? preparation->textures(*data_.device.allocator, *data_.device.rhi)
                    : std::make_shared<SampledTextureCache>(*data_.device.allocator, *data_.device.rhi),
        preparation ? SceneMaterialTable::CacheScope::Shared : SceneMaterialTable::CacheScope::Private,
        context.renderSettings->faceSdfFeature);
    data_.inventory.pixels = std::make_unique<ImmutableBytePool>();
    data_.bindings.bindlessTextures = context.bindlessTextures;
    data_.geometry.cullingEnabled = context.cullingEnabled;
    data_.bindings.computeSkinningEnabled = context.computeSkinning;
    data_.bindings.shaderDirectory = context.shaderDirectory;
    data_.geometry.qaInstanceCount = std::max(context.qaInstanceCount, 1U);
    data_.view.setSettings(*context.renderSettings);
    data_.view.renderWidth = context.renderExtent.width;
    data_.surface.referenceCameraPrepared =
        context.referenceCameraPrograms || context.referenceSceneDepthPrograms ||
        context.referenceSceneVisibilityPrograms || context.referenceSceneObjectVisibilityPrograms ||
        (data_.view.settings->cameraView && data_.view.settings->cameraView->referenceCalibration.has_value());
    data_.inventory.faceSdfPrepared = data_.view.settings->faceSdfFeature;
    data_.inventory.platformPrepared = data_.view.settings->showcasePlatformFeature;
    data_.geometry.gpuCullingEnabled = context.gpuCulling && !data_.view.features.depthOnly;
    data_.geometry.visibilityPrototype = context.visibilityPrototype && data_.geometry.gpuCullingEnabled;
    data_.device.maxDrawIndirectCount = std::max(1U, context.maxDrawIndirectCount);
    data_.bindings.rampAtlasPath = context.rampAtlasPath;
    data_.bindings.environmentSource = context.environment;
    data_.shadows.imageView = context.shadowImageView;
    data_.shadows.sampler = context.shadowSampler;
}

std::size_t mesh::MeshAssetLoader::prepareMeshes(const RenderContext& context, const scene::ResourceLayout& layout,
                                                 SceneMaterialCache& sceneMaterials, bool blocking) {
    const auto initialTextureStats = data_.inventory.materials.cache().statistics();
    const auto& resolvedAssetPath = context.scene.resources.front().path;
    const auto budget =
        blocking ? GltfSceneImageCache::budget(std::getenv("AZURERENDER_SCENE_IMAGE_CACHE_MIB")) : 0;
    GltfSceneImageCache images(budget);
    const auto loadMesh = [&](std::size_t key, double* decodeMs = nullptr) -> LoadedAsset {
        const auto& path = layout.paths.at(key);
        if (context.preparedMeshes) {
            const auto found = context.preparedMeshes->find(path);
            if (found != context.preparedMeshes->end()) {
                if (!found->second) throw std::invalid_argument("Missing prepared mesh: " + path);
                return *found->second;
            }
        }
        const auto start = std::chrono::steady_clock::now();
        bool selfContained = false;
        auto mesh =
            loadSceneGltfAsset(key == 0 ? resolvedAssetPath : path, selfContained, budget ? &images : nullptr);
        if (decodeMs)
            *decodeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return mesh;
    };
    auto& primary = data_.inventory.meshes.front();
    primary = loadMesh(0);
    preparePreview(primary, resolvedAssetPath);
    const auto predecodedProfiles =
        context.preparedMeshes
            ? predecodeMaterialProfiles(sceneMaterials, layout.paths, layout.materials, *context.preparedMeshes)
            : 0;
    data_.inventory.jointBounds.clear();
    data_.inventory.jointBounds.reserve(data_.inventory.meshes.size());
    data_.inventory.gpu.emplace(
        *data_.device.allocator,
        [backend = data_.device.rhi](const rhi::GpuBuffer& source, const rhi::GpuBuffer& destination,
                                     VkDeviceSize bytes) { backend->copyBuffer(source, destination, bytes); },
        layout.paths.size());
    const auto prepareMesh = [&](std::size_t key) {
        applyMaterialBindings(data_.inventory.meshes.at(key), layout.materials.at(key), &sceneMaterials);
        queueMeshUpload(key);
    };
    prepareMesh(0);
    if (!data_.view.features.depthOnly)
        enqueueLoad("shared textures", loadTimings_.sharedTexturesMs, [this] { createTexture(); }, true);
    std::vector<double> decodeTimes(layout.paths.size() - 1);
    double prepareAdditionalMs = 0;
    const auto loadAdditional = [&](std::size_t index) { return loadMesh(index + 1, &decodeTimes[index]); };
    const auto prepareAdditional = [&](std::size_t index, LoadedAsset mesh) {
        const auto start = std::chrono::steady_clock::now();
        const auto key = index + 1;
        data_.inventory.meshes.at(key) = std::move(mesh);
        prepareMesh(key);
        if (key % 16 == 0 || key + 1 == layout.paths.size())
            loadJobs_.push_back([this, key, initialTextureStats] {
                const auto& stats = data_.inventory.materials.cache().statistics();
                RuntimeDiagnostics::instance().info(
                    "render",
                    "Scene material progress: resource=" + std::to_string(key) +
                        ", elapsedMs=" + std::to_string(loadTimings_.materialUploadMs) +
                        ", hashMs=" + std::to_string(stats.hashMs - initialTextureStats.hashMs) +
                        ", mipMs=" + std::to_string(stats.mipMs - initialTextureStats.mipMs) + ", uploadMs=" +
                        std::to_string(stats.uploadMs - initialTextureStats.uploadMs) + ", transferredBytes=" +
                        std::to_string(stats.transferredPixelBytes - initialTextureStats.transferredPixelBytes) +
                        ", discardedBytes=" +
                        std::to_string(stats.discardedPixelBytes - initialTextureStats.discardedPixelBytes));
            });
        prepareAdditionalMs +=
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    // A level can pre-load just its animated meshes. Missing static meshes
    // are still independent reads. Keep fully prepared and staged loads serial.
    const bool readAhead = blocking && !context.backgroundPipelinePreparation && data_.device.preparationWorkers &&
                           std::any_of(layout.paths.begin() + 1, layout.paths.end(), [&](const auto& path) {
                               return !context.preparedMeshes || !context.preparedMeshes->count(path);
                           });
    prepareSceneMeshes(layout.paths.size() - 1, readAhead ? data_.device.preparationWorkers : nullptr,
                       loadAdditional, prepareAdditional);
    // ResourceLayout deduplicates instances. The first resource may be a static prop.
    std::size_t clips = 0, animatedMeshes = 0, animatedSkins = 0;
    for (const auto& mesh : data_.inventory.meshes) {
        if (mesh.animations.empty()) continue;
        clips += mesh.animations.size();
        ++animatedMeshes;
        if (mesh.hasSkin) ++animatedSkins;
    }
    RuntimeDiagnostics::instance().print(
        "asset", "Animations: " + std::to_string(clips) + " (animated resources=" + std::to_string(animatedMeshes) +
                     ", with joint palettes=" + std::to_string(animatedSkins) + ")");
    if (budget) {
        const auto stats = images.statistics();
        RuntimeDiagnostics::instance().info("render", "Scene decode cache: hits=" + std::to_string(stats.hits) +
                                                          ", reusedBytes=" + std::to_string(stats.reusedBytes) +
                                                          ", retainedBytes=" + std::to_string(stats.retainedBytes) +
                                                          ", budget=" + std::to_string(budget));
    }
    const double decodeSumMs = std::accumulate(decodeTimes.begin(), decodeTimes.end(), 0.0);
    RuntimeDiagnostics::instance().info(
        "render", "Additional scene meshes: count=" + std::to_string(decodeTimes.size()) +
                      ", readAhead=" + std::to_string(readAhead) + ", decodeSumMs=" + std::to_string(decodeSumMs) +
                      ", prepareMs=" + std::to_string(prepareAdditionalMs));
    return predecodedProfiles;
}

void mesh::MeshAssetLoader::enqueueLoad(std::string label, double& elapsed, std::function<void()> action,
                                        bool alwaysReport) {
    loadJobs_.push_back([label = std::move(label), &elapsed, action = std::move(action), alwaysReport] {
        const auto start = std::chrono::steady_clock::now();
        action();
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        elapsed += ms;
        if (alwaysReport || ms >= 1000)
            RuntimeDiagnostics::instance().info("render",
                                                "Scene load " + label + ": " + std::to_string(ms) + " ms");
    });
}

// Queue by key. Pixel preparation and registration run in layout order
// on the loading thread. Deferred jobs borrow only the published slots.
void mesh::MeshAssetLoader::queueMeshUpload(std::size_t key) {
    auto& mesh = data_.inventory.meshes.at(key);
    data_.inventory.jointBounds.push_back(JointBounds::build(mesh));
    const auto range = data_.inventory.materials.registerMesh(key, mesh.materials.size());
    data_.inventory.emissionTracks.append(range.first, mesh.materials);
    decodedMaterialPixelBytes_ += SceneDiagnostics::materialSourcePixelBytes(mesh);
    enqueueLoad("mesh " + std::to_string(key), loadTimings_.meshUploadMs,
                [this, key] { data_.inventory.gpu->upload(key, data_.inventory.meshes.at(key)); });
    for (auto& material : mesh.materials)
        prepareMaterialPixels(material, *data_.inventory.pixels);
    for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
        for (unsigned slot = 0; slot < mesh::kMaterialTextureSlots; ++slot) {
            enqueueLoad("material resource=" + std::to_string(key) + " material=" + std::to_string(index) +
                            " slot=" + std::to_string(slot),
                        loadTimings_.materialUploadMs, [this, key, index, slot] {
                            auto& source = data_.inventory.meshes.at(key);
                            data_.inventory.materials.upload(data_.inventory.materials.globalIndex(key, index),
                                                             slot, source.materials.at(index));
                        });
        }
    }
}

void mesh::MeshAssetLoader::configureMaterialAccess(const RenderContext& context) {
    // The full material inventory must fit an ordinary descriptor layout.
    // The material set shares the stage budget with view and feature sets.
    // Storage images 37 and 52 consume non-sampled slots, not sampler capacity.
    using Uniforms = mesh::MeshUniformBuffers;
    constexpr unsigned storageImages = 2;
    constexpr auto nonStorageBuffers = Uniforms::bindingCount + storageImages;
    constexpr auto fragmentExtras = Uniforms::fragmentCount + storageImages;
    const std::uint64_t indexedSlots =
        mesh::kSharedTextureSlots + std::uint64_t{mesh::kMaterialTextureSlots} * data_.inventory.materials.size();
    data_.bindings.probeFieldActive = !data_.view.features.depthOnly &&
                                      data_.view.scene.reflectionProbe.field.has_value() &&
                                      !data_.view.scene.reflectionProbe.texture.empty();
    data_.view.scene.viewFog.validate();
    const std::uint32_t fogSlots = !data_.view.features.depthOnly && data_.view.scene.viewFog.enabled ? 1U : 0U;
    if (fogSlots && !data_.device.rhi->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT, true))
        throw std::runtime_error("View fog requires linear RGBA16F sampling");
    const auto& limits = context.descriptorLimits;
    if ((limits.maxBoundDescriptorSets && limits.maxBoundDescriptorSets < 3) ||
        (limits.maxDescriptorSetUniformBuffers && limits.maxDescriptorSetUniformBuffers < Uniforms::bindingCount) ||
        (limits.maxPerStageDescriptorUniformBuffers &&
         limits.maxPerStageDescriptorUniformBuffers < std::max(Uniforms::vertexCount, Uniforms::fragmentCount)) ||
        (limits.maxUniformBufferRange &&
         limits.maxUniformBufferRange < sizeof(SceneReferenceObjectShadowRasterArray)))
        throw std::runtime_error("Mesh uniform buffers cannot fit the device descriptor limits");
    if ((limits.maxPerStageDescriptorStorageImages && limits.maxPerStageDescriptorStorageImages < storageImages) ||
        (limits.maxDescriptorSetStorageImages && limits.maxDescriptorSetStorageImages < storageImages))
        throw std::runtime_error("Mesh storage images cannot fit the device descriptor limits");
    if ((limits.maxPerStageDescriptorStorageBuffers &&
         limits.maxPerStageDescriptorStorageBuffers < (data_.bindings.probeFieldActive ? 7U : 6U) + fogSlots) ||
        (limits.maxDescriptorSetStorageBuffers &&
         limits.maxDescriptorSetStorageBuffers < (data_.outline.projectionEnabled ? 12U : 11U) +
                                                     (data_.bindings.probeFieldActive ? 1U : 0U) + fogSlots))
        throw std::runtime_error("Scene storage buffers cannot fit the selected material layout");
    data_.lighting.irradianceBufferBudget = limits.maxStorageBufferRange;
    RenderDeviceCapabilities capabilities;
    capabilities.descriptorIndexingSupported = context.bindlessTextures;
    capabilities.descriptorIndexingEnabled = context.bindlessTextures;
    capabilities.limits = limits;
    data_.lighting.irradianceClipmapActive =
        !data_.view.features.depthOnly && !data_.view.scene.irradianceVolume.asset.empty() &&
        readIrradianceResourceKind(std::filesystem::u8path(data_.view.scene.irradianceVolume.asset)) ==
            IrradianceResourceKind::Clipmap;
    const std::uint32_t irradianceSlots = data_.lighting.irradianceClipmapActive ? 6U : 0U;
    ResourceAccessRequirements requirements{
        indexedSlots + 5 + irradianceSlots + 2 * fogSlots, 16 + irradianceSlots + 2 * fogSlots,
        6 + fragmentExtras + (data_.bindings.probeFieldActive ? 1U : 0U) + fogSlots};
    requirements.separateImageSlots = requirements.fixedSeparateImageSlots = 1;
    requirements.separateSamplerSlots = requirements.fixedSeparateSamplerSlots = 1;
    requirements.fragmentColorAttachments = sceneColorAttachmentCount(context);
    requirements.vertexCombinedImageSamplers =
        data_.outline.projectionEnabled ? data_.inventory.materials.size() : 0;
    requirements.fixedVertexCombinedImageSamplers = data_.outline.projectionEnabled ? 1 : 0;
    requirements.vertexBuffers = Uniforms::vertexCount + (data_.outline.projectionEnabled ? 6 : 5);
    requirements.descriptorSetBuffers = nonStorageBuffers + (data_.outline.projectionEnabled ? 12U : 11U) +
                                        (data_.bindings.probeFieldActive ? 1U : 0U) + fogSlots;
    auto access = ResourceAccessProfile::select(capabilities, requirements);
    auto objectRequirements = requirements;
    objectRequirements.sampledImageSlots += 3;
    objectRequirements.fixedSampledImageSlots += 3;
    objectRequirements.separateImageSlots += 3;
    objectRequirements.fixedSeparateImageSlots += 3;
    const auto objectAccess = ResourceAccessProfile::select(capabilities, objectRequirements);
    const bool objectRequested =
        data_.view.features.shadows &&
        std::any_of(data_.view.scene.nodes.begin(), data_.view.scene.nodes.end(),
                    [](const auto& node) { return node.objectShadow && node.objectShadow->enabled; });
    data_.shadows.objectShadowMaxDimension = limits.maxImageDimension2D;
    const bool objectFormat = data_.device.rhi->supportsSampledImage(VK_FORMAT_D16_UNORM, true) &&
                              (!data_.shadows.objectShadowMaxDimension ||
                               data_.shadows.objectShadowMaxDimension >= ObjectShadowAtlas::kWidth);
    if (objectRequested) {
        if (!objectFormat || objectAccess.mode == ResourceAccessMode::Unsupported)
            throw std::runtime_error(
                "Object shadows require sampled D16, a 4096 atlas and three additional sampled-image slots: " +
                objectAccess.diagnostic);
        access = objectAccess;
    }
    data_.shadows.objectShadowPrepared = data_.view.features.shadows && objectFormat &&
                                         objectAccess.mode != ResourceAccessMode::Unsupported &&
                                         objectAccess.mode == access.mode;
    if (access.mode == ResourceAccessMode::Unsupported) throw std::runtime_error(access.diagnostic);
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS)
    auto radianceRequirements = data_.shadows.objectShadowPrepared ? objectRequirements : requirements;
    if (kSurfaceRadianceDiagnostics) {
        ++radianceRequirements.fragmentBuffers;
        ++radianceRequirements.descriptorSetBuffers;
    }
    if (kSurfaceRadianceFrameSelection) {
        ++radianceRequirements.fragmentBuffers;
        ++radianceRequirements.descriptorSetBuffers;
        ++radianceRequirements.sampledImageSlots;
        ++radianceRequirements.fixedSampledImageSlots;
    }
    radianceRequirements.sampledImageSlots += 4;
    radianceRequirements.fixedSampledImageSlots += 4;
    radianceRequirements.fragmentColorAttachments =
        std::max<std::uint64_t>(6, radianceRequirements.fragmentColorAttachments);
    const auto plainOrdinary = [](const LoadedAsset& mesh) {
        return std::any_of(mesh.primitives.begin(), mesh.primitives.end(), [&](const AssetPrimitive& primitive) {
            if (!primitive.indexCount || primitive.materialIndex >= mesh.materials.size()) return false;
            const auto& material = mesh.materials[primitive.materialIndex];
            return ordinaryOpaqueMaterial(material) && !extendedMaterialLighting(material) &&
                   !material.coverageTexture.present;
        });
    };
    const bool hasRadianceMaterial =
        std::any_of(data_.inventory.meshes.begin(), data_.inventory.meshes.end(), plainOrdinary);
    data_.surface.surfaceRadianceCapable =
        !data_.view.features.depthOnly && hasRadianceMaterial && context.fragmentPrimitiveIdentity &&
        context.fragmentQuadControl && limits.maxColorAttachments >= 6 && context.renderSettings &&
        context.renderSettings->sceneLightingEnabled &&
        ResourceAccessProfile::select(capabilities, radianceRequirements).mode == access.mode &&
        SurfaceRadianceCache::supported(*data_.device.rhi, context.renderExtent,
                                        static_cast<unsigned>(mesh::kMaxFramesInFlight));
#else
    data_.surface.surfaceRadianceCapable = false;
#endif
    data_.shadows.historyCapable = false;
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    auto historyRequirements = data_.shadows.objectShadowPrepared ? objectRequirements : requirements;
    historyRequirements.fragmentBuffers += 3;
    historyRequirements.descriptorSetBuffers += 3;
    data_.shadows.historyCapable =
        data_.view.features.shadows && !data_.surface.surfaceRadianceCapable && context.fragmentPrimitiveIdentity &&
        context.fragmentStorageAtomics && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        limits.maxPerStageDescriptorStorageBuffers >= historyRequirements.fragmentBuffers - fragmentExtras &&
        limits.maxDescriptorSetStorageBuffers >= historyRequirements.descriptorSetBuffers - nonStorageBuffers &&
        std::uint64_t(context.renderExtent.width) * context.renderExtent.height * 8 <=
            limits.maxStorageBufferRange &&
        96 + 8 * std::max<std::uint64_t>(data_.geometry.qaInstanceCount, data_.view.scene.nodes.size()) <=
            limits.maxStorageBufferRange &&
        ResourceAccessProfile::select(capabilities, historyRequirements).mode == access.mode &&
        ShadowHistoryCache::fits(context.renderExtent, 2, 1);
#endif
    data_.bindings.bindlessTextures = access.mode == ResourceAccessMode::Indexed;
    data_.surface.opaqueRadianceCapable = false;
#if !defined(AZURE_SURFACE_RADIANCE_PROGRAMS) && !defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    if (context.physicalDevice && context.fragmentStorageAtomics && context.fragmentPrimitiveIdentity &&
        data_.bindings.bindlessTextures && data_.shadows.objectShadowPrepared &&
        data_.lighting.irradianceClipmapActive && data_.bindings.probeFieldActive && context.renderSettings &&
        context.renderSettings->sceneLightingEnabled && data_.view.features.reflections &&
        context.renderSettings->screenSpaceReflection.enabled && context.displayMaskEnabled &&
        !data_.surface.referenceCameraPrepared) {
        auto cacheRequirements = objectRequirements;
        ++cacheRequirements.fragmentBuffers;
        ++cacheRequirements.descriptorSetBuffers;
        data_.surface.opaqueRadianceCapable =
            limits.maxPerStageDescriptorStorageBuffers >= cacheRequirements.fragmentBuffers - fragmentExtras &&
            limits.maxDescriptorSetStorageBuffers >= cacheRequirements.descriptorSetBuffers - nonStorageBuffers &&
            ResourceAccessProfile::select(capabilities, cacheRequirements).mode == access.mode;
    }
#endif
    auto active = data_.shadows.objectShadowPrepared ? objectRequirements : requirements;
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS)
    if (data_.surface.surfaceRadianceCapable) active = radianceRequirements;
#endif
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    if (data_.shadows.historyCapable) active = historyRequirements;
#endif
    if (data_.surface.opaqueRadianceCapable) {
        ++active.fragmentBuffers;
        ++active.descriptorSetBuffers;
    }
    data_.bindings.indexedMaterialReserve =
        data_.bindings.bindlessTextures
            ? indexedMaterialReserve(std::getenv("AZURERENDER_INDEXED_MATERIAL_RESERVE"),
                                     data_.inventory.materials.size(), capabilities, active)
            : 0U;
    if (data_.bindings.indexedMaterialReserve)
        RuntimeDiagnostics::instance().info("render", "Indexed material capacity: " +
                                                          std::to_string(data_.bindings.indexedMaterialReserve));
    azurerender::RuntimeDiagnostics::instance().info(
        "render",
        "Character texture access: " + std::string(data_.bindings.bindlessTextures ? "indexed" : "fixed") +
            ", requested slots=" + std::to_string(indexedSlots) +
            ", stage sampler limit=" + std::to_string(limits.maxPerStageDescriptorSamplers));
}

void mesh::MeshAssetLoader::queueViewResources(const RenderContext& context) {
    // Deferred jobs share a single view snapshot. No frame, preparation cache
    // or caller-owned settings can outlive the synchronous part of the load.
    pending_ = context;
    pending_->renderSettings = data_.view.settings;
    pending_->preparedMeshes = nullptr;
    pending_->sceneViewPreparation = nullptr;
    pending_->commands = nullptr;
    pending_->submissionCounters = nullptr;
    pending_->localReadReport = nullptr;
    const bool referenceObjectRaster =
        !data_.view.features.depthOnly && mesh::SurfaceResources::referenceDemand(context).objects;
    enqueueLoad(
        "buffers", loadTimings_.buffersMs,
        [this, referenceObjectRaster] {
            data_.inventory.loadedBindPoses.clear();
            data_.inventory.loadedBindPoses.reserve(data_.inventory.meshes.size());
            data_.inventory.loadedAnimations.clear();
            data_.inventory.loadedAnimations.reserve(data_.inventory.meshes.size());
            for (const auto& mesh : data_.inventory.meshes) {
                data_.inventory.loadedBindPoses.push_back(
                    std::make_shared<const AssetPose>(bindAnimationPose(mesh)));
                data_.inventory.loadedAnimations.emplace_back(mesh);
            }
            programs_.createUniformBuffers(referenceObjectRaster, pending_->descriptorLimits.maxSamplerLodBias);
            features_.geometry.attach(*pending_);
            if (!data_.view.features.depthOnly && data_.view.scene.viewFog.enabled)
                data_.lighting.fog = std::make_unique<ViewFogResources>(
                    *data_.device.rhi, data_.view.scene.viewFog, static_cast<unsigned>(mesh::kMaxFramesInFlight),
                    data_.bindings.shaderDirectory);
        },
        true);
    enqueueLoad(
        "skinning", loadTimings_.skinningMs, [this] { features_.geometry.buildDeformationResources(); }, true);

    enqueueLoad(
        "descriptors", loadTimings_.descriptorsMs,
        [this] {
            features_.attachTargets(*pending_, data_);
            programs_.rebuildSceneBindings();
        },
        true);
    if (!pending_->backgroundPipelinePreparation) {
        // Keep the synchronous load job atomic and retain its aggregate timing.
        enqueueLoad(
            "pipelines", loadTimings_.pipelinesMs,
            [this] {
                runLoadPhase("createGraphicsPipeline", [&] { programs_.createGraphicsPipeline(*pending_); });
                if (!data_.view.features.depthOnly)
                    runLoadPhase("initializeMotion", [&] {
                        features_.geometry.initializeMotion(*pending_, data_.reflection.ownedMotion.get());
                    });
                runLoadPhase("buildSceneState", [&] { frame_.buildSceneState(); });
            },
            true);
    }
}

} // namespace azurerender
