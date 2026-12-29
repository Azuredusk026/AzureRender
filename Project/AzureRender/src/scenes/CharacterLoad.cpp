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
#include "scenes/CharacterViewFogFeature.hpp"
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
    sceneTransforms_.clear();
    const auto prepareStart = std::chrono::steady_clock::now();
    loadTimings_ = {};
    decodedMaterialPixelBytes_ = 0;
    bindLoadContext(context);
    if (context.scene.resources.empty()) throw std::runtime_error("Scene must reference at least one asset");
    scene_ = context.scene;
    sceneWorldCoordinates_ = context.sceneWorldCoordinates;
    const scene::ResourceLayout layout(scene_);
    if (layout.paths.size() > UINT32_MAX) throw std::overflow_error("Too many distinct meshes");
    sceneMeshes_.resize(layout.paths.size());
    loadedResourceMeshKeys_ = layout.identities;
    SceneMaterialCache localMaterials(*materialPixelPool_);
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
        context.shadowCascadeCount != kShadowCascadeCount)
        throw std::invalid_argument("Unsupported main light cascade count");
    activeShadowCascades_ = context.shadowCascadeCount;
    mainLightShadowFilter_ = context.mainLightShadowFilter;
    shadowCascadeResolution_ = context.shadowMapSize / 2;
    allocator_ = context.allocator;
    if (allocator_ == nullptr) {
        throw std::runtime_error("RenderContext must carry the engine GPU allocator");
    }
    rhi_ = context.rhi;
    if (rhi_ == nullptr) {
        throw std::runtime_error("RenderContext must carry the engine RHI");
    }

    if (!context.renderSettings) throw std::invalid_argument("Scene load requires render settings");
    auto* preparation = context.sceneViewPreparation;
    materialTable_.initialize(preparation ? preparation->textures(*allocator_, *rhi_)
                                          : std::make_shared<SampledTextureCache>(*allocator_, *rhi_),
                              preparation ? SceneMaterialTable::CacheScope::Shared
                                          : SceneMaterialTable::CacheScope::Private,
                              context.renderSettings->faceSdfFeature);
    materialPixelPool_ = std::make_unique<ImmutableBytePool>();
    bindlessTextures_ = context.bindlessTextures;
    cullingEnabled_ = context.cullingEnabled;
    computeIblEnabled_ = context.rgba16fStorageImage;
    computeSkinningEnabled_ = context.computeSkinning;
    shaderDirectory_ = context.shaderDirectory;
    qaInstanceCount_ = std::max(context.qaInstanceCount, 1U);
    renderSettings_ = context.renderSettings;
    referenceCameraPrepared_ =
        context.referenceCameraPrograms || context.referenceSceneDepthPrograms ||
        context.referenceSceneVisibilityPrograms || context.referenceSceneObjectVisibilityPrograms ||
        (renderSettings_->cameraView && renderSettings_->cameraView->referenceCalibration.has_value());
    faceSdfPrepared_ = renderSettings_->faceSdfFeature;
    platformPrepared_ = renderSettings_->showcasePlatformFeature;
    gpuCullingEnabled_ = context.gpuCulling;
    visibilityPrototype_ = context.visibilityPrototype && context.gpuCulling;
    multiDrawIndirect_ = context.multiDrawIndirect;
    maxDrawIndirectCount_ = std::max(1U, context.maxDrawIndirectCount);
    rampAtlasPath_ = context.rampAtlasPath;
    environmentSource_ = context.environment;
    shadowImageView_ = context.shadowImageView;
    shadowSampler_ = context.shadowSampler;
}

std::size_t CharacterSceneRenderer::prepareMeshes(const RenderContext& context,
                                                  const scene::ResourceLayout& layout,
                                                  SceneMaterialCache& sceneMaterials, bool blocking) {
    const auto initialTextureStats = materialTable_.cache().statistics();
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
    auto& primary = sceneMeshes_.front();
    primary = loadMesh(0);
    preparePreview(primary, resolvedAssetPath);
    const auto predecodedProfiles =
        context.preparedMeshes
            ? predecodeMaterialProfiles(sceneMaterials, layout.paths, layout.materials, *context.preparedMeshes)
            : 0;
    jointBounds_.clear();
    jointBounds_.reserve(sceneMeshes_.size());
    meshes_.emplace(
        *allocator_,
        [backend = rhi_](const rhi::GpuBuffer& source, const rhi::GpuBuffer& destination, VkDeviceSize bytes) {
            backend->copyBuffer(source, destination, bytes);
        },
        layout.paths.size());
    const auto prepareMesh = [&](std::size_t key) {
        applyMaterialBindings(sceneMeshes_.at(key), layout.materials.at(key), &sceneMaterials);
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
        sceneMeshes_.at(key) = std::move(mesh);
        prepareMesh(key);
        if (key % 16 == 0 || key + 1 == layout.paths.size())
            loadJobs_.push_back([this, key, initialTextureStats] {
                const auto& stats = materialTable_.cache().statistics();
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
    const bool readAhead = blocking && !context.backgroundPipelinePreparation && preparationWorkers_ &&
                           std::any_of(layout.paths.begin() + 1, layout.paths.end(), [&](const auto& path) {
                               return !context.preparedMeshes || !context.preparedMeshes->count(path);
                           });
    prepareSceneMeshes(layout.paths.size() - 1, readAhead ? preparationWorkers_ : nullptr, loadAdditional,
                       prepareAdditional);
    // ResourceLayout deduplicates instances. The first resource may be a static prop.
    std::size_t clips = 0, animatedMeshes = 0, animatedSkins = 0;
    for (const auto& mesh : sceneMeshes_) {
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
    auto& mesh = sceneMeshes_.at(key);
    jointBounds_.push_back(JointBounds::build(mesh));
    materialTable_.registerMesh(key, mesh.materials.size());
    decodedMaterialPixelBytes_ += SceneDiagnostics::materialSourcePixelBytes(mesh);
    enqueueLoad("mesh " + std::to_string(key), loadTimings_.meshUploadMs,
                [this, key] { meshes_->upload(key, sceneMeshes_.at(key)); });
    for (auto& material : mesh.materials) prepareMaterialPixels(material, *materialPixelPool_);
    for (std::size_t index = 0; index < mesh.materials.size(); ++index) {
        for (unsigned slot = 0; slot < kMaterialTextureSlots; ++slot) {
            enqueueLoad("material resource=" + std::to_string(key) + " material=" + std::to_string(index) +
                            " slot=" + std::to_string(slot),
                        loadTimings_.materialUploadMs, [this, key, index, slot] {
                            auto& source = sceneMeshes_.at(key);
                            materialTable_.upload(materialTable_.globalIndex(key, index), slot,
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
    outlineProjectionEnabled_ = std::any_of(sceneMeshes_.begin(), sceneMeshes_.end(), hasProjection);
    if (outlineProjectionEnabled_)
        enqueueLoad("outline projection", loadTimings_.materialUploadMs,
                    [this, limit = context.descriptorLimits.maxStorageBufferRange] {
                        std::vector<LoadedAsset*> meshes;
                        meshes.reserve(sceneMeshes_.size());
                        for (auto& mesh : sceneMeshes_) meshes.push_back(&mesh);
                        for (auto* mesh : meshes)
                            for (auto& material : mesh->materials)
                                if (material.outlineSurface.present)
                                    restoreMaterialPixel(material, AssetMaterial::PixelKind::OutlineMask);
                        const auto data = buildOutlineProjectionData(meshes, limit);
                        outlineProjection_ = std::make_unique<OutlineProjectionResources>(*allocator_, limit);
                        outlineProjection_->initialize(data, materialTable_.cache());
                    });
}

void CharacterSceneRenderer::configureMaterialAccess(const RenderContext& context) {
    // The full material inventory must fit an ordinary descriptor layout.
    // Combined image samplers consume both sampler and sampled-image limits;
    // The fragment stage also carries one uniform and six storage buffers.
    const std::uint64_t indexedSlots =
        kSharedTextureSlots + std::uint64_t{kMaterialTextureSlots} * totalMaterialCount();
    probeFieldActive_ = scene_.reflectionProbe.field.has_value() && !scene_.reflectionProbe.texture.empty();
    scene_.viewFog.validate();
    const std::uint32_t fogSlots = scene_.viewFog.enabled ? 1U : 0U;
    if (fogSlots && !rhi_->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT, true))
        throw std::runtime_error("View fog requires linear RGBA16F sampling");
    const auto& limits = context.descriptorLimits;
    if ((limits.maxPerStageDescriptorStorageBuffers &&
         limits.maxPerStageDescriptorStorageBuffers < (probeFieldActive_ ? 7U : 6U) + fogSlots) ||
        (limits.maxDescriptorSetStorageBuffers &&
         limits.maxDescriptorSetStorageBuffers <
             (outlineProjectionEnabled_ ? 12U : 11U) + (probeFieldActive_ ? 1U : 0U) + fogSlots))
        throw std::runtime_error("Scene storage buffers cannot fit the selected material layout");
    irradianceBufferBudget_ = limits.maxStorageBufferRange;
    RenderDeviceCapabilities capabilities;
    capabilities.descriptorIndexingSupported = context.bindlessTextures;
    capabilities.descriptorIndexingEnabled = context.bindlessTextures;
    capabilities.limits = limits;
    irradianceClipmapActive_ =
        !scene_.irradianceVolume.asset.empty() &&
        readIrradianceResourceKind(std::filesystem::u8path(scene_.irradianceVolume.asset)) ==
            IrradianceResourceKind::Clipmap;
    const std::uint32_t irradianceSlots = irradianceClipmapActive_ ? 6U : 0U;
    ResourceAccessRequirements requirements{indexedSlots + 5 + irradianceSlots + 2 * fogSlots,
                                            16 + irradianceSlots + 2 * fogSlots,
                                            7 + (probeFieldActive_ ? 1U : 0U) + fogSlots};
    requirements.separateImageSlots = requirements.fixedSeparateImageSlots = 1;
    requirements.separateSamplerSlots = requirements.fixedSeparateSamplerSlots = 1;
    requirements.fragmentColorAttachments = sceneColorAttachmentCount(context);
    requirements.vertexCombinedImageSamplers = outlineProjectionEnabled_ ? totalMaterialCount() : 0;
    requirements.fixedVertexCombinedImageSamplers = outlineProjectionEnabled_ ? 1 : 0;
    requirements.vertexBuffers = outlineProjectionEnabled_ ? 7 : 6;
    requirements.descriptorSetBuffers =
        (outlineProjectionEnabled_ ? 13U : 12U) + (probeFieldActive_ ? 1U : 0U) + fogSlots;
    auto access = ResourceAccessProfile::select(capabilities, requirements);
    auto objectRequirements = requirements;
    objectRequirements.sampledImageSlots += 3;
    objectRequirements.fixedSampledImageSlots += 3;
    objectRequirements.separateImageSlots += 3;
    objectRequirements.fixedSeparateImageSlots += 3;
    const auto objectAccess = ResourceAccessProfile::select(capabilities, objectRequirements);
    const bool objectRequested = std::any_of(scene_.nodes.begin(), scene_.nodes.end(), [](const auto& node) {
        return node.objectShadow && node.objectShadow->enabled;
    });
    objectShadowMaxDimension_ = limits.maxImageDimension2D;
    const bool objectFormat =
        rhi_->supportsSampledImage(VK_FORMAT_D16_UNORM, true) &&
        (!objectShadowMaxDimension_ || objectShadowMaxDimension_ >= ObjectShadowAtlas::kWidth);
    if (objectRequested) {
        if (!objectFormat || objectAccess.mode == ResourceAccessMode::Unsupported)
            throw std::runtime_error(
                "Object shadows require sampled D16, a 4096 atlas and three additional sampled-image slots: " +
                objectAccess.diagnostic);
        access = objectAccess;
    }
    objectShadowPrepared_ =
        objectFormat && objectAccess.mode != ResourceAccessMode::Unsupported && objectAccess.mode == access.mode;
    if (access.mode == ResourceAccessMode::Unsupported) throw std::runtime_error(access.diagnostic);
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS)
    auto radianceRequirements = objectShadowPrepared_ ? objectRequirements : requirements;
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
    const bool hasRadianceMaterial = std::any_of(sceneMeshes_.begin(), sceneMeshes_.end(), plainOrdinary);
    surfaceRadianceCapable_ =
        hasRadianceMaterial && context.fragmentPrimitiveIdentity && context.fragmentQuadControl &&
        limits.maxColorAttachments >= 6 && context.renderSettings &&
        context.renderSettings->sceneLightingEnabled &&
        ResourceAccessProfile::select(capabilities, radianceRequirements).mode == access.mode &&
        SurfaceRadianceCache::supported(*rhi_, context.renderExtent, static_cast<unsigned>(kMaxFramesInFlight));
#else
    surfaceRadianceCapable_ = false;
#endif
    shadowHistoryCapable_ = false;
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    auto historyRequirements = objectShadowPrepared_ ? objectRequirements : requirements;
    historyRequirements.fragmentBuffers += 3;
    historyRequirements.descriptorSetBuffers += 3;
    shadowHistoryCapable_ =
        !surfaceRadianceCapable_ && context.fragmentPrimitiveIdentity && context.fragmentStorageAtomics &&
        context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        limits.maxPerStageDescriptorStorageBuffers >= historyRequirements.fragmentBuffers &&
        limits.maxDescriptorSetStorageBuffers >= historyRequirements.descriptorSetBuffers &&
        std::uint64_t(context.renderExtent.width) * context.renderExtent.height * 8 <=
            limits.maxStorageBufferRange &&
        96 + 8 * std::max<std::uint64_t>(qaInstanceCount_, scene_.nodes.size()) <= limits.maxStorageBufferRange &&
        ResourceAccessProfile::select(capabilities, historyRequirements).mode == access.mode &&
        ShadowHistoryCache::fits(context.renderExtent, 2, 1);
#endif
    bindlessTextures_ = access.mode == ResourceAccessMode::Indexed;
    opaqueRadianceCapable_ = false;
#if !defined(AZURE_SURFACE_RADIANCE_PROGRAMS) && !defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    if (context.physicalDevice && context.fragmentStorageAtomics && context.fragmentPrimitiveIdentity &&
        bindlessTextures_ && objectShadowPrepared_ && irradianceClipmapActive_ && probeFieldActive_ &&
        context.renderSettings && context.renderSettings->sceneLightingEnabled &&
        context.renderSettings->screenSpaceReflection.enabled && context.displayMaskEnabled &&
        !referenceCameraPrepared_) {
        auto cacheRequirements = objectRequirements;
        ++cacheRequirements.fragmentBuffers;
        ++cacheRequirements.descriptorSetBuffers;
        opaqueRadianceCapable_ =
            limits.maxPerStageDescriptorStorageBuffers >= cacheRequirements.fragmentBuffers &&
            limits.maxDescriptorSetStorageBuffers >= cacheRequirements.descriptorSetBuffers &&
            ResourceAccessProfile::select(capabilities, cacheRequirements).mode == access.mode;
    }
#endif
    auto active = objectShadowPrepared_ ? objectRequirements : requirements;
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS)
    if (surfaceRadianceCapable_) active = radianceRequirements;
#endif
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    if (shadowHistoryCapable_) active = historyRequirements;
#endif
    if (opaqueRadianceCapable_) {
        ++active.fragmentBuffers;
        ++active.descriptorSetBuffers;
    }
    indexedMaterialReserve_ = bindlessTextures_
        ? indexedMaterialReserve(std::getenv("AZURERENDER_INDEXED_MATERIAL_RESERVE"), totalMaterialCount(),
                                 capabilities, active)
        : 0U;
    if (indexedMaterialReserve_)
        RuntimeDiagnostics::instance().info("render", "Indexed material capacity: " +
                                                         std::to_string(indexedMaterialReserve_));
    azurerender::RuntimeDiagnostics::instance().info(
        "render", "Character texture access: " + std::string(bindlessTextures_ ? "indexed" : "fixed") +
                      ", requested slots=" + std::to_string(indexedSlots) +
                      ", stage sampler limit=" + std::to_string(limits.maxPerStageDescriptorSamplers));
}

void CharacterSceneRenderer::queueViewResources(const RenderContext& context) {
    const bool referenceObjectRaster = referenceDemand(context).objects;
    enqueueLoad(
        "buffers", loadTimings_.buffersMs,
        [this, referenceObjectRaster, maximumSamplerLodBias = context.descriptorLimits.maxSamplerLodBias] {
            loadedBindPoses_.clear();
            loadedBindPoses_.reserve(sceneMeshes_.size());
            loadedAnimations_.clear();
            loadedAnimations_.reserve(sceneMeshes_.size());
            for (const auto& mesh : sceneMeshes_) {
                loadedBindPoses_.push_back(std::make_shared<const AssetPose>(bindAnimationPose(mesh)));
                loadedAnimations_.emplace_back(mesh);
            }
            createUniformBuffers(referenceObjectRaster, maximumSamplerLodBias);
            createJointBuffers();
            if (scene_.viewFog.enabled)
                viewFog_ = std::make_unique<ViewFogFeature>(
                    *rhi_, scene_.viewFog, static_cast<unsigned>(kMaxFramesInFlight), shaderDirectory_);
        },
        true);
    enqueueLoad("skinning", loadTimings_.skinningMs, [this] { createComputeSkinningResources(); }, true);

    enqueueLoad(
        "descriptors", loadTimings_.descriptorsMs,
        [this, context] {
            createOverlayDepth(context);
            if (objectShadowPrepared_) {
                objectShadowAtlas_ = std::make_unique<ObjectShadowAtlas>(*rhi_, context.compactObjectShadows);
                objectShadowAtlas_->initialize();
            }
            const auto file =
                kShadowBoundsTilesPerGroup == 8 ? "/shadow_bounds_batch.comp.spv" : "/shadow_bounds.comp.spv";
            const auto code = readBinaryFile(shaderDirectory_ + file);
            for (auto& bounds : shadowBounds_) {
                bounds = std::make_unique<ShadowTileBounds>(*rhi_);
                bounds->initialize(code, shadowImageView_, shadowSampler_, context.shadowMapSize,
                                   objectShadowPrepared_ ? kObjectShadowCapacity : 0, kShadowBoundsTilesPerGroup);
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
