#include "scenes/CharacterSceneRenderer.hpp"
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
#if defined(AZURE_BATCHED_SHADOW_BOUNDS)
static constexpr unsigned kShadowBoundsTilesPerGroup = 8;
#else
static constexpr unsigned kShadowBoundsTilesPerGroup = 1;
#endif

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

void CharacterSceneRenderer::initializeLoad(const RenderContext& context, bool blocking) {
    view_.transforms.clear();
    const auto prepareStart = std::chrono::steady_clock::now();
    loadTimings_ = {};
    decodedMaterialPixelBytes_ = 0;
    bindLoadContext(context);
    if (context.scene.resources.empty()) throw std::runtime_error("Scene must reference at least one asset");
    view_.scene = context.scene;
    view_.worldCoordinates = context.sceneWorldCoordinates;
    const scene::ResourceLayout layout(view_.scene);
    if (layout.paths.size() > UINT32_MAX) throw std::overflow_error("Too many distinct meshes");
    inventory_.meshes.resize(layout.paths.size());
    inventory_.loadedResourceMeshKeys = layout.identities;
    SceneMaterialCache localMaterials(*inventory_.pixels);
    auto* preparation = context.sceneViewPreparation;
    auto& sceneMaterials = preparation ? preparation->materials() : localMaterials;
    const auto initialMaterialHits = sceneMaterials.hits;
    const auto predecodedProfiles = prepareMeshes(context, layout, sceneMaterials, blocking);
    queueOutlineProjection(context);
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

void CharacterSceneRenderer::bindLoadContext(const RenderContext& context) {
    if (context.shadowCascadeCount != 0 && context.shadowCascadeCount != 2 &&
        context.shadowCascadeCount != mesh::kShadowCascadeCount)
        throw std::invalid_argument("Unsupported main light cascade count");
    shadows_.activeShadowCascades = context.shadowCascadeCount;
    shadows_.filter = context.mainLightShadowFilter;
    shadows_.cascadeResolution = context.shadowMapSize / 2;
    device_ = context.deviceContext();
    if (device_.allocator == nullptr) {
        throw std::runtime_error("RenderContext must carry the engine GPU allocator");
    }
    if (device_.rhi == nullptr) {
        throw std::runtime_error("RenderContext must carry the engine RHI");
    }

    if (!context.renderSettings) throw std::invalid_argument("Scene load requires render settings");
    auto* preparation = context.sceneViewPreparation;
    inventory_.materials.initialize(preparation ? preparation->textures(*device_.allocator, *device_.rhi)
                                          : std::make_shared<SampledTextureCache>(*device_.allocator, *device_.rhi),
                              preparation ? SceneMaterialTable::CacheScope::Shared
                                          : SceneMaterialTable::CacheScope::Private,
                              context.renderSettings->faceSdfFeature);
    inventory_.pixels = std::make_unique<ImmutableBytePool>();
    bindings_.bindlessTextures = context.bindlessTextures;
    skin_.cullingEnabled = context.cullingEnabled;
    bindings_.computeSkinningEnabled = context.computeSkinning;
    bindings_.shaderDirectory = context.shaderDirectory;
    skin_.qaInstanceCount = std::max(context.qaInstanceCount, 1U);
    view_.settings = context.renderSettings;
    surface_.referenceCameraPrepared =
        context.referenceCameraPrograms || context.referenceSceneDepthPrograms ||
        context.referenceSceneVisibilityPrograms || context.referenceSceneObjectVisibilityPrograms ||
        (view_.settings->cameraView && view_.settings->cameraView->referenceCalibration.has_value());
    inventory_.faceSdfPrepared = view_.settings->faceSdfFeature;
    inventory_.platformPrepared = view_.settings->showcasePlatformFeature;
    skin_.gpuCullingEnabled = context.gpuCulling;
    skin_.visibilityPrototype = context.visibilityPrototype && context.gpuCulling;
    device_.maxDrawIndirectCount = std::max(1U, context.maxDrawIndirectCount);
    bindings_.rampAtlasPath = context.rampAtlasPath;
    bindings_.environmentSource = context.environment;
    shadows_.imageView = context.shadowImageView;
    shadows_.sampler = context.shadowSampler;
}

std::size_t CharacterSceneRenderer::prepareMeshes(const RenderContext& context,
                                                  const scene::ResourceLayout& layout,
                                                  SceneMaterialCache& sceneMaterials, bool blocking) {
    const auto initialTextureStats = inventory_.materials.cache().statistics();
    const auto& resolvedAssetPath = context.scene.resources.front().path;
    const auto budget = blocking ? GltfSceneImageCache::budget(std::getenv("AZURERENDER_SCENE_IMAGE_CACHE_MIB")) : 0;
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
        auto mesh = loadSceneGltfAsset(key == 0 ? resolvedAssetPath : path, selfContained, budget ? &images : nullptr);
        if (decodeMs)
            *decodeMs =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return mesh;
    };
    auto& primary = inventory_.meshes.front();
    primary = loadMesh(0);
    preparePreview(primary, resolvedAssetPath);
    const auto predecodedProfiles =
        context.preparedMeshes
            ? predecodeMaterialProfiles(sceneMaterials, layout.paths, layout.materials, *context.preparedMeshes)
            : 0;
    inventory_.jointBounds.clear();
    inventory_.jointBounds.reserve(inventory_.meshes.size());
    inventory_.gpu.emplace(
        *device_.allocator,
        [backend = device_.rhi](const rhi::GpuBuffer& source, const rhi::GpuBuffer& destination, VkDeviceSize bytes) {
            backend->copyBuffer(source, destination, bytes);
        },
        layout.paths.size());
    const auto prepareMesh = [&](std::size_t key) {
        applyMaterialBindings(inventory_.meshes.at(key), layout.materials.at(key), &sceneMaterials);
        queueMeshUpload(key);
    };
    prepareMesh(0);
    enqueueLoad("shared textures", loadTimings_.sharedTexturesMs, [this] { createTexture(); }, true);
    std::vector<double> decodeTimes(layout.paths.size() - 1);
    double prepareAdditionalMs = 0;
    const auto loadAdditional = [&](std::size_t index) { return loadMesh(index + 1, &decodeTimes[index]); };
    const auto prepareAdditional = [&](std::size_t index, LoadedAsset mesh) {
        const auto start = std::chrono::steady_clock::now();
        const auto key = index + 1;
        inventory_.meshes.at(key) = std::move(mesh);
        prepareMesh(key);
        if (key % 16 == 0 || key + 1 == layout.paths.size())
            loadJobs_.push_back([this, key, initialTextureStats] {
                const auto& stats = inventory_.materials.cache().statistics();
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
    const bool readAhead = blocking && !context.backgroundPipelinePreparation && device_.preparationWorkers &&
                           std::any_of(layout.paths.begin() + 1, layout.paths.end(), [&](const auto& path) {
                               return !context.preparedMeshes || !context.preparedMeshes->count(path);
                           });
    prepareSceneMeshes(layout.paths.size() - 1, readAhead ? device_.preparationWorkers : nullptr, loadAdditional,
                       prepareAdditional);
    // ResourceLayout deduplicates instances. The first resource may be a static prop.
    std::size_t clips = 0, animatedMeshes = 0, animatedSkins = 0;
    for (const auto& mesh : inventory_.meshes) {
        if (mesh.animations.empty()) continue;
        clips += mesh.animations.size();
        ++animatedMeshes;
        if (mesh.hasSkin) ++animatedSkins;
    }
    RuntimeDiagnostics::instance().print("asset", "Animations: " + std::to_string(clips) +
        " (animated resources=" + std::to_string(animatedMeshes) +
        ", with joint palettes=" + std::to_string(animatedSkins) + ")");
    if (budget) {
        const auto stats = images.statistics();
        RuntimeDiagnostics::instance().info("render", "Scene decode cache: hits=" + std::to_string(stats.hits) +
            ", reusedBytes=" + std::to_string(stats.reusedBytes) +
            ", retainedBytes=" + std::to_string(stats.retainedBytes) + ", budget=" + std::to_string(budget));
    }
    const double decodeSumMs = std::accumulate(decodeTimes.begin(), decodeTimes.end(), 0.0);
    RuntimeDiagnostics::instance().info("render",
                                        "Additional scene meshes: count=" + std::to_string(decodeTimes.size()) +
                                            ", readAhead=" + std::to_string(readAhead) +
                                            ", decodeSumMs=" + std::to_string(decodeSumMs) +
                                            ", prepareMs=" + std::to_string(prepareAdditionalMs));
    return predecodedProfiles;
}

void CharacterSceneRenderer::enqueueLoad(std::string label, double& elapsed, std::function<void()> action,
                                         bool alwaysReport) {
    loadJobs_.push_back([label = std::move(label), &elapsed, action = std::move(action), alwaysReport] {
        const auto start = std::chrono::steady_clock::now();
        action();
        const auto ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        elapsed += ms;
        if (alwaysReport || ms >= 1000)
            RuntimeDiagnostics::instance().info("render",
                                                "Scene load " + label + ": " + std::to_string(ms) + " ms");
    });
}

// Queue by key. Pixel preparation and registration run in layout order
// on the loading thread. Deferred jobs borrow only the published slots.
void CharacterSceneRenderer::queueMeshUpload(std::size_t key) {
    auto& mesh = inventory_.meshes.at(key);
    inventory_.jointBounds.push_back(JointBounds::build(mesh));
    inventory_.materials.registerMesh(key, mesh.materials.size());
    decodedMaterialPixelBytes_ += SceneDiagnostics::materialSourcePixelBytes(mesh);
    enqueueLoad("mesh " + std::to_string(key), loadTimings_.meshUploadMs,
                [this, key] { inventory_.gpu->upload(key, inventory_.meshes.at(key)); });
    for (auto& material : mesh.materials) prepareMaterialPixels(material, *inventory_.pixels);
    for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
        for (unsigned slot = 0; slot < mesh::kMaterialTextureSlots; ++slot) {
            enqueueLoad("material resource=" + std::to_string(key) + " material=" + std::to_string(index) +
                            " slot=" + std::to_string(slot),
                        loadTimings_.materialUploadMs, [this, key, index, slot] {
                            auto& source = inventory_.meshes.at(key);
                            inventory_.materials.upload(inventory_.materials.globalIndex(key, index), slot,
                                                  source.materials.at(index));
                        });
        }
    }
}

void CharacterSceneRenderer::queueOutlineProjection(const RenderContext& context) {
    const auto hasProjection = [](const LoadedAsset& mesh) {
        return std::any_of(mesh.materials.begin(), mesh.materials.end(),
                           [](const AssetMaterial& material) { return material.outlineSurface.present; });
    };
    outline_.projectionEnabled = std::any_of(inventory_.meshes.begin(), inventory_.meshes.end(), hasProjection);
    if (outline_.projectionEnabled)
        enqueueLoad("outline projection", loadTimings_.materialUploadMs,
                    [this, limit = context.descriptorLimits.maxStorageBufferRange] {
                        std::vector<LoadedAsset*> meshes;
                        meshes.reserve(inventory_.meshes.size());
                        for (auto& mesh : inventory_.meshes) meshes.push_back(&mesh);
                        for (auto* mesh : meshes)
                            for (auto& material : mesh->materials)
                                if (material.outlineSurface.present)
                                    restoreMaterialPixel(material, AssetMaterial::PixelKind::OutlineMask);
                        const auto data = buildOutlineProjectionData(meshes, limit);
                        outline_.projection = std::make_unique<OutlineProjectionResources>(*device_.allocator, limit);
                        outline_.projection->initialize(data, inventory_.materials.cache());
                    });
}

void CharacterSceneRenderer::configureMaterialAccess(const RenderContext& context) {
    // The full material inventory must fit an ordinary descriptor layout.
    // Combined image samplers consume both sampler and sampled-image limits;
    // The fragment stage also carries one uniform and six storage buffers.
    const std::uint64_t indexedSlots =
        mesh::kSharedTextureSlots + std::uint64_t{mesh::kMaterialTextureSlots} * totalMaterialCount();
    bindings_.probeFieldActive = view_.scene.reflectionProbe.field.has_value() && !view_.scene.reflectionProbe.texture.empty();
    view_.scene.viewFog.validate();
    const std::uint32_t fogSlots = view_.scene.viewFog.enabled ? 1U : 0U;
    if (fogSlots && !device_.rhi->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT, true))
        throw std::runtime_error("View fog requires linear RGBA16F sampling");
    const auto& limits = context.descriptorLimits;
    if ((limits.maxPerStageDescriptorStorageBuffers &&
         limits.maxPerStageDescriptorStorageBuffers < (bindings_.probeFieldActive ? 7U : 6U) + fogSlots) ||
        (limits.maxDescriptorSetStorageBuffers &&
         limits.maxDescriptorSetStorageBuffers <
             (outline_.projectionEnabled ? 12U : 11U) + (bindings_.probeFieldActive ? 1U : 0U) + fogSlots))
        throw std::runtime_error("Scene storage buffers cannot fit the selected material layout");
    lighting_.irradianceBufferBudget = limits.maxStorageBufferRange;
    RenderDeviceCapabilities capabilities;
    capabilities.descriptorIndexingSupported = context.bindlessTextures;
    capabilities.descriptorIndexingEnabled = context.bindlessTextures;
    capabilities.limits = limits;
    lighting_.irradianceClipmapActive =
        !view_.scene.irradianceVolume.asset.empty() &&
        readIrradianceResourceKind(std::filesystem::u8path(view_.scene.irradianceVolume.asset)) ==
            IrradianceResourceKind::Clipmap;
    const std::uint32_t irradianceSlots = lighting_.irradianceClipmapActive ? 6U : 0U;
    ResourceAccessRequirements requirements{indexedSlots + 5 + irradianceSlots + 2 * fogSlots,
                                            16 + irradianceSlots + 2 * fogSlots,
                                            7 + (bindings_.probeFieldActive ? 1U : 0U) + fogSlots};
    requirements.separateImageSlots = requirements.fixedSeparateImageSlots = 1;
    requirements.separateSamplerSlots = requirements.fixedSeparateSamplerSlots = 1;
    requirements.fragmentColorAttachments = sceneColorAttachmentCount(context);
    requirements.vertexCombinedImageSamplers = outline_.projectionEnabled ? totalMaterialCount() : 0;
    requirements.fixedVertexCombinedImageSamplers = outline_.projectionEnabled ? 1 : 0;
    requirements.vertexBuffers = outline_.projectionEnabled ? 7 : 6;
    requirements.descriptorSetBuffers =
        (outline_.projectionEnabled ? 13U : 12U) + (bindings_.probeFieldActive ? 1U : 0U) + fogSlots;
    auto access = ResourceAccessProfile::select(capabilities, requirements);
    auto objectRequirements = requirements;
    objectRequirements.sampledImageSlots += 3;
    objectRequirements.fixedSampledImageSlots += 3;
    objectRequirements.separateImageSlots += 3;
    objectRequirements.fixedSeparateImageSlots += 3;
    const auto objectAccess = ResourceAccessProfile::select(capabilities, objectRequirements);
    const bool objectRequested = std::any_of(view_.scene.nodes.begin(), view_.scene.nodes.end(), [](const auto& node) {
        return node.objectShadow && node.objectShadow->enabled;
    });
    shadows_.objectShadowMaxDimension = limits.maxImageDimension2D;
    const bool objectFormat =
        device_.rhi->supportsSampledImage(VK_FORMAT_D16_UNORM, true) &&
        (!shadows_.objectShadowMaxDimension || shadows_.objectShadowMaxDimension >= ObjectShadowAtlas::kWidth);
    if (objectRequested) {
        if (!objectFormat || objectAccess.mode == ResourceAccessMode::Unsupported)
            throw std::runtime_error(
                "Object shadows require sampled D16, a 4096 atlas and three additional sampled-image slots: " +
                objectAccess.diagnostic);
        access = objectAccess;
    }
    shadows_.objectShadowPrepared =
        objectFormat && objectAccess.mode != ResourceAccessMode::Unsupported && objectAccess.mode == access.mode;
    if (access.mode == ResourceAccessMode::Unsupported) throw std::runtime_error(access.diagnostic);
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS)
    auto radianceRequirements = shadows_.objectShadowPrepared ? objectRequirements : requirements;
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
    const bool hasRadianceMaterial = std::any_of(inventory_.meshes.begin(), inventory_.meshes.end(), plainOrdinary);
    surface_.surfaceRadianceCapable =
        hasRadianceMaterial && context.fragmentPrimitiveIdentity && context.fragmentQuadControl &&
        limits.maxColorAttachments >= 6 && context.renderSettings &&
        context.renderSettings->sceneLightingEnabled &&
        ResourceAccessProfile::select(capabilities, radianceRequirements).mode == access.mode &&
        SurfaceRadianceCache::supported(*device_.rhi, context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight));
#else
    surface_.surfaceRadianceCapable = false;
#endif
    shadows_.historyCapable = false;
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    auto historyRequirements = shadows_.objectShadowPrepared ? objectRequirements : requirements;
    historyRequirements.fragmentBuffers += 3;
    historyRequirements.descriptorSetBuffers += 3;
    shadows_.historyCapable =
        !surface_.surfaceRadianceCapable && context.fragmentPrimitiveIdentity && context.fragmentStorageAtomics &&
        context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        limits.maxPerStageDescriptorStorageBuffers >= historyRequirements.fragmentBuffers &&
        limits.maxDescriptorSetStorageBuffers >= historyRequirements.descriptorSetBuffers &&
        std::uint64_t(context.renderExtent.width) * context.renderExtent.height * 8 <=
            limits.maxStorageBufferRange &&
        96 + 8 * std::max<std::uint64_t>(skin_.qaInstanceCount, view_.scene.nodes.size()) <= limits.maxStorageBufferRange &&
        ResourceAccessProfile::select(capabilities, historyRequirements).mode == access.mode &&
        ShadowHistoryCache::fits(context.renderExtent, 2, 1);
#endif
    bindings_.bindlessTextures = access.mode == ResourceAccessMode::Indexed;
    surface_.opaqueRadianceCapable = false;
#if !defined(AZURE_SURFACE_RADIANCE_PROGRAMS) && !defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    if (context.physicalDevice && context.fragmentStorageAtomics && context.fragmentPrimitiveIdentity &&
        bindings_.bindlessTextures && shadows_.objectShadowPrepared && lighting_.irradianceClipmapActive && bindings_.probeFieldActive &&
        context.renderSettings && context.renderSettings->sceneLightingEnabled &&
        context.renderSettings->screenSpaceReflection.enabled && context.displayMaskEnabled &&
        !surface_.referenceCameraPrepared) {
        auto cacheRequirements = objectRequirements;
        ++cacheRequirements.fragmentBuffers;
        ++cacheRequirements.descriptorSetBuffers;
        surface_.opaqueRadianceCapable =
            limits.maxPerStageDescriptorStorageBuffers >= cacheRequirements.fragmentBuffers &&
            limits.maxDescriptorSetStorageBuffers >= cacheRequirements.descriptorSetBuffers &&
            ResourceAccessProfile::select(capabilities, cacheRequirements).mode == access.mode;
    }
#endif
    auto active = shadows_.objectShadowPrepared ? objectRequirements : requirements;
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS)
    if (surface_.surfaceRadianceCapable) active = radianceRequirements;
#endif
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    if (shadows_.historyCapable) active = historyRequirements;
#endif
    if (surface_.opaqueRadianceCapable) {
        ++active.fragmentBuffers;
        ++active.descriptorSetBuffers;
    }
    bindings_.indexedMaterialReserve = bindings_.bindlessTextures
        ? indexedMaterialReserve(std::getenv("AZURERENDER_INDEXED_MATERIAL_RESERVE"), totalMaterialCount(),
                                 capabilities, active)
        : 0U;
    if (bindings_.indexedMaterialReserve)
        RuntimeDiagnostics::instance().info("render", "Indexed material capacity: " +
                                                         std::to_string(bindings_.indexedMaterialReserve));
    azurerender::RuntimeDiagnostics::instance().info(
        "render", "Character texture access: " + std::string(bindings_.bindlessTextures ? "indexed" : "fixed") +
                      ", requested slots=" + std::to_string(indexedSlots) +
                      ", stage sampler limit=" + std::to_string(limits.maxPerStageDescriptorSamplers));
}

void CharacterSceneRenderer::queueViewResources(const RenderContext& context) {
    const bool referenceObjectRaster = referenceDemand(context).objects;
    enqueueLoad(
        "buffers", loadTimings_.buffersMs,
        [this, referenceObjectRaster, maximumSamplerLodBias = context.descriptorLimits.maxSamplerLodBias] {
            inventory_.loadedBindPoses.clear();
            inventory_.loadedBindPoses.reserve(inventory_.meshes.size());
            inventory_.loadedAnimations.clear();
            inventory_.loadedAnimations.reserve(inventory_.meshes.size());
            for (const auto& mesh : inventory_.meshes) {
                inventory_.loadedBindPoses.push_back(std::make_shared<const AssetPose>(bindAnimationPose(mesh)));
                inventory_.loadedAnimations.emplace_back(mesh);
            }
            createUniformBuffers(referenceObjectRaster, maximumSamplerLodBias);
            createJointBuffers();
            if (view_.scene.viewFog.enabled)
                lighting_.fog = std::make_unique<ViewFogResources>(
                    *device_.rhi, view_.scene.viewFog, static_cast<unsigned>(mesh::kMaxFramesInFlight), bindings_.shaderDirectory);
        },
        true);
    enqueueLoad("skinning", loadTimings_.skinningMs, [this] { createComputeSkinningResources(); }, true);

    enqueueLoad(
        "descriptors", loadTimings_.descriptorsMs,
        [this, context] {
            createOverlayDepth(context);
            if (shadows_.objectShadowPrepared) {
                shadows_.objectAtlas = std::make_unique<ObjectShadowAtlas>(*device_.rhi, context.compactObjectShadows);
                shadows_.objectAtlas->initialize();
            }
            const auto file =
                kShadowBoundsTilesPerGroup == 8 ? "/shadow_bounds_batch.comp.spv" : "/shadow_bounds.comp.spv";
            const auto code = readBinaryFile(bindings_.shaderDirectory + file);
            for (auto& bounds : shadows_.bounds) {
                bounds = std::make_unique<ShadowTileBounds>(*device_.rhi);
                bounds->initialize(code, shadows_.imageView, shadows_.sampler, context.shadowMapSize,
                                   shadows_.objectShadowPrepared ? kObjectShadowCapacity : 0, kShadowBoundsTilesPerGroup);
            }
            rebuildSceneBindings();
        },
        true);
    if (context.backgroundPipelinePreparation) {
        graphicsPreparationContext_ = context;
        graphicsPreparationContext_->sceneViewPreparation = nullptr;
    } else {
        // Keep the synchronous load job atomic and retain its aggregate timing.
        enqueueLoad(
            "pipelines", loadTimings_.pipelinesMs,
            [this, context] {
                runLoadPhase("createGraphicsPipeline", [&] { createGraphicsPipeline(context); });
                runLoadPhase("initializeMotion", [&] { initializeMotion(context); });
                runLoadPhase("buildSceneState", [&] { buildSceneState(); });
            },
            true);
    }
}

} // namespace azurerender
