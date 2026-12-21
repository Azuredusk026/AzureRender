#include "scenes/CharacterSceneRenderer.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/RenderSettings.hpp"
#include "render/ViewFogBindingJson.hpp"
#include "rhi/VulkanRhi.hpp"
#include "scenes/CharacterProgramOptions.hpp"
#include "scenes/CharacterViewFogFeature.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <iomanip>
#include <limits>
#include <optional>
#include <ostream>
#include <sstream>
#include <utility>
#include <vector>

namespace azurerender {

SceneReferenceDepthPass::Demand CharacterSceneRenderer::referenceDemand(const RenderContext& context) {
    return SceneReferenceDepthPass::requested(
        {context.referenceSceneDepthPrograms, context.referenceSceneVisibilityPrograms,
         context.referenceSceneObjectVisibilityPrograms},
        context.renderSettings && context.renderSettings->cameraView ? &*context.renderSettings->cameraView
                                                                     : nullptr);
}

std::optional<SceneReferenceDepthCapture> CharacterSceneRenderer::readReferenceSceneDepth() const {
    return referencePass_.read();
}

CharacterSceneRenderer::CharacterSceneRenderer(bool localLighting) : localLighting_(localLighting) {
}
CharacterSceneRenderer::~CharacterSceneRenderer() = default;

SceneRendererCapabilities CharacterSceneRenderer::capabilities() const {
    SceneRendererCapabilities caps;
    caps.requiresSceneDepth = true;
    caps.requiresSceneNormal = true;
    caps.supportsProjectionOffset = true;
    caps.supportsMotionVectors = true;
    caps.supportsMultisampleShading = !localLighting_;
    caps.supportsMaterialDisplayTransform = true;
    caps.supportsMaterialLightingReception = true;
    caps.supportsNprRampComposition = true;
    caps.supportsMaterialCoverage = true;
    caps.supportsReferenceCamera = true;
    caps.diagnosticViewNames = {
        "Beauty", "World Normal", "Internal Outline", "Shadow Map", "Depth",
    };
    return caps;
}

void CharacterSceneRenderer::onLoad(const RenderContext& context) {
    while (!prepareLoad(context, std::numeric_limits<double>::max())) {
    }
    RuntimeDiagnostics::instance().info(
        "render", "Optional resources: faceSdfTextures=" + std::to_string(materialTable_.faceSdfCount()) +
                      ", showcasePlatform=" + (platformPrepared_ ? "true" : "false"));
}

bool CharacterSceneRenderer::prepareLoad(const RenderContext& context, double budgetMs) {
    const auto start = std::chrono::steady_clock::now();
    if (!loadInitialized_) {
        loadInitialized_ = true;
        preparationWorkers_ = context.preparationWorkers;
        initializeLoad(context, budgetMs == std::numeric_limits<double>::max());
    }
    do {
        if (loadJobs_.empty()) break;
        auto job = std::move(loadJobs_.front());
        loadJobs_.pop_front();
        job();
    } while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() <
             budgetMs);
    if (!loadJobs_.empty() || !finishPreparedGraphics()) return false;
    materialTable_.finish();
    return true;
}

bool CharacterSceneRenderer::finishPreparedGraphics() {
    if (!graphicsPreparationContext_) return true;
    if (!graphicsPreparation_.valid()) {
        graphicsPreparation_ =
            std::async(std::launch::async, [this, context = *graphicsPreparationContext_]() mutable {
                const auto start = std::chrono::steady_clock::now();
                // A background loader owns its dispatch pool. Render-thread workers
                // may be recording the main view while this view prepares pipelines.
                std::optional<RecordingWorkerPool> workers;
                if (context.preparationWorkers && dynamic_cast<rhi::VulkanRhi*>(rhi_)) {
                    const auto available = context.preparationWorkers->recordingThreadCount() - 1;
                    workers.emplace(std::min<std::size_t>(available, 2));
                }
                context.preparationWorkers = workers ? &*workers : nullptr;
                createGraphicsPipeline(context);
                loadTimings_.pipelinesMs =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            });
    }
    if (graphicsPreparation_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return false;
    graphicsPreparation_.get();
    initializeMotion(*graphicsPreparationContext_);
    buildSceneState();
    frameRenderSettings_ = *graphicsPreparationContext_->renderSettings;
    renderSettings_ = &frameRenderSettings_;
    graphicsPreparationContext_.reset();
    return true;
}

bool CharacterSceneRenderer::reuseScene(const RenderContext& context) {
    if (!shadowBinding().matches(context)) return false;
    if (!referencePass_.compatible(referenceDemand(context), context.referenceObjectVisibilityNumerics))
        return false;
    if (!objectShadowPrepared_ &&
        std::any_of(context.scene.nodes.begin(), context.scene.nodes.end(),
                    [](const auto& node) { return node.objectShadow && node.objectShadow->enabled; }))
        return false;
    if (scene_.reflectionProbe.texture != context.scene.reflectionProbe.texture) return false;
    if (scene_.reflectionProbe.field.has_value() != context.scene.reflectionProbe.field.has_value()) return false;
    if (scene_.reflectionProbe.field && scene_.reflectionProbe.field->gpuRows({1, 1, 0, 0}, false) !=
                                            context.scene.reflectionProbe.field->gpuRows({1, 1, 0, 0}, false))
        return false;
    if (scene_.irradianceVolume.asset != context.scene.irradianceVolume.asset ||
        scene_.irradianceVolume.variants != context.scene.irradianceVolume.variants)
        return false;
    if (nlohmann::json(scene_.viewFog) != nlohmann::json(context.scene.viewFog)) return false;
    if (context.renderSettings->faceSdfFeature != faceSdfPrepared_ ||
        context.renderSettings->showcasePlatformFeature != platformPrepared_)
        return false;
    const scene::ResourceLayout layout(context.scene);
    if (scene::ResourceLayout(scene_).keys != layout.keys) return false;
    auto identities = layout.identities;
    const auto plane = PlanarReflectionView::select(context.scene);
    if (plane != planarIndex_) return false;
    if (plane && context.scene.nodes[*plane].renderComponents->get<scene::PlanarReflector>()->resolutionScale
              != scene_.nodes[*plane].renderComponents->get<scene::PlanarReflector>()->resolutionScale)
        return false;
    auto light = SceneIndirectLight::create(context.scene);
    if (bool(indirectLight_) != bool(light) || (light && light->rows().size() != indirectLight_->rows().size()))
        return false;
    planarSources_.reset(context.scene, plane);
    indirectLight_ = std::move(light);
    scene_ = context.scene;
    loadedResourceMeshKeys_ = std::move(identities);
    cachedMeshFrameInfo_.clear();
    cachedNodeLayoutValid_ = false;
    transparentMeshCacheValid_ = false;
    playback_.resetForReuse();
    ++temporalSceneGeneration_;
    invalidateTemporalHistory();
    return true;
}

void CharacterSceneRenderer::onSwapchainRecreate(const RenderContext& context) {
    shadowBinding().requireCompatible(context);
    invalidateTemporalHistory();
    motion_.releaseTarget();
    gpuTransparentSort_.reset();
    gpuTransparentTickets_ = {};
    gpuTransparentAttempted_ = false;
    gpuTransparentFallback_.clear();
    renderSettings_ = context.renderSettings;
    // The pass or an optional attachment contract has changed.
    releaseGraphicsPipelines();
    destroyOverlayDepth();
    createOverlayDepth(context);
    rebuildSceneBindings();
    createGraphicsPipeline(context);
    initializeMotion(context);
}

void CharacterSceneRenderer::onViewportResize(const RenderContext& context) {
    shadowBinding().requireCompatible(context);
    // Optional targets can choose different attachment formats or become available
    // under a different pixel budget. Re-evaluate their full resource profile.
    if (localPass_) localPass_->releaseTargets();
    if ((!localPass_ && context.sceneRenderPass != sampling_.renderPass()) ||
        context.rasterizationSamples != rasterizationSamples_ ||
        bool(snapshotMultisampling_) != (context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT) ||
        surfaceRadianceCapable_ || shadowHistoryCapable_ || referencePass_.ready() ||
        referencePass_.hasObjects() || referenceDemand(context).depth || referenceDemand(context).objects ||
        planar_ || screenReflectionPrepared() ||
        (context.renderSettings && context.renderSettings->screenSpaceReflection.enabled) ||
        snapshotSurfaceFormat(context) != reflectionSurfaceFormat_) {
        onSwapchainRecreate(context);
        return;
    }
    invalidateTemporalHistory();
    motion_.releaseTarget();
    gpuTransparentSort_.reset();
    gpuTransparentTickets_ = {};
    gpuTransparentAttempted_ = false;
    gpuTransparentFallback_.clear();
    renderSettings_ = context.renderSettings;
    radianceSelection_.reset();
    occlusion_.reset();
    conservativeClipMatrices_.clear();
    configureOcclusionExtent(context);
    outlineMaskViewExtent_ = context.renderExtent;
    const auto previous = snapshotMultisampling_ ? snapshotMultisampling_->sourcePassLease() : nullptr;
    snapshotMultisampling_.reset();
    releaseSnapshotAttachments();
    createSnapshotAttachments(context, previous);
    if (previous && snapshotMultisampling_->sourcePassLease() != previous) {
        onSwapchainRecreate(context);
        return;
    }
    if (singlePassOpaquePrepared_) writeOpaqueSsrResolveDescriptors();
    rebuildSceneBindings();
    initializeMotion(context);
    RuntimeDiagnostics::instance().info(
        "render", "Scene pipelines retained on viewport resize: samples=" + std::to_string(rasterizationSamples_));
}

void CharacterSceneRenderer::onUnload(const RenderContext& context) {
    if (graphicsPreparation_.valid()) {
        try {
            graphicsPreparation_.get();
        } catch (...) { /* A discarded renderer still owns partial resources. */
        }
    }
    graphicsPreparationContext_.reset();
    invalidateTemporalHistory();
    (void)context;
    loadJobs_.clear();
    loadInitialized_ = false;
    destroyResources();
    transparencyScratch_ = {};
    transparentTopologies_.clear();
    preparationWorkers_ = nullptr;
    clusteredLightGrid_.reset();
    faceSdfHeadNode_.reset();
}

void CharacterSceneRenderer::appendHudText(std::ostringstream& text) const {
    SceneDiagnostics::appendHudText(
        text, {sceneMeshes_.front(), playback_.clip(), playback_.time(), playback_.playing()});
}

const RendererSceneState* CharacterSceneRenderer::sceneState() const noexcept {
    return &state_;
}

void CharacterSceneRenderer::restartPlayback() {
    playback_.restart();
}

void CharacterSceneRenderer::setPlaybackPlaying(bool playing) {
    playback_.setPlaying(playing);
}

void CharacterSceneRenderer::appendCaptureManifestFields(std::ostream& json) const {
    using Report = SceneDiagnostics;
    const auto slot = static_cast<unsigned>(currentFrame_);
    std::vector<Report::Mesh> meshes;
    meshes.reserve(sceneMeshes_.size() - 1);
    for (std::size_t key = 1; key < sceneMeshes_.size(); ++key)
        meshes.push_back({sceneMeshes_[key], materialTable_.range(key).first});
    const Report::Geometry geometry{sceneMeshes_.front(), meshes, sceneInstances_, instanceSnapshot_.get()};
    const Report::Lighting lighting{surfaceRadiance_.get(),
                                    radianceSelection_,
                                    kSurfaceRadianceFrameSelection && kSurfaceRadianceDiagnostics ? 32U : 1U,
                                    singlePassOpaquePrepared_,
                                    singlePassOpaqueActive_,
                                    opaqueRadiance_ != nullptr,
                                    opaqueRadianceActive_,
                                    opaqueRadiance_ ? opaqueRadiance_->buffer(0).size * kMaxFramesInFlight : 0,
                                    shadowHistory_.get(),
                                    shadowHistoryRequests_,
                                    shadowHistoryEligible_,
                                    shadowHistoryHits_};
    std::uint64_t vertices = 0, bytes = 0;
    if (computeSkinningEnabled_) {
        for (const auto& buffer : skinnedVertexBuffers_) bytes += buffer.size;
        for (const auto& dispatch : skinningDispatches_)
            vertices += std::uint64_t(dispatch.parameters.vertexCount) * dispatch.parameters.instanceCount;
    }
    const auto& bounds = shadowBounds_.at(slot);
    const auto& sort = gpuTransparentTickets_[slot];
    const Report::GeometryStats stats{
        loadedResourceMeshKeys_.size(),
        sceneTransforms_.statistics(),
        loadedBindPoses_.size(),
        bindPoseCachedCopies_,
        bindPoseSharedInstances_,
        computeSkinningEnabled_ ? skinningDispatches_.size() : 0,
        vertices,
        bytes,
        computeSkinningEnabled_ ? staticSkinningOutputs_.at(slot).reusedCount() : 0,
        computeSkinningEnabled_ ? staticSkinningOutputs_.at(slot).reusedVertexCount() : 0,
        bounds ? bounds->tilesPerGroup() : 0,
        sort.has_value(),
        gpuTransparentSort_ ? gpuTransparentSort_->bytes() : 0,
        sort ? sort->vertexCount : 0,
        gpuTransparentFallback_,
        jointCapacity_,
        vertexCapacity_};
    const Report::Frame frame{slot,
                              occlusion_,
                              motion_,
                              materialFrame().temporalSamples,
                              sampling_,
                              qaIsolationMode_,
                              scene_.irradianceVolume.sampling,
                              irradianceClipmapActive_,
                              !irradianceVariants_.empty(),
                              !irradianceVolume_.cells.empty()};
    const auto extent = screenReflectionPrepared() ? screenReflectionOutput(0).extent : VkExtent2D{};
    const Report::Reflection reflection{reflectionSurfaceFormat_ == VK_FORMAT_R32G32B32A32_SFLOAT,
                                        screenReflectionPrepared(),
                                        reflectionActive_[slot],
                                        reflectionShadingActive_[slot],
                                        projectedReflections_ != nullptr,
                                        reflectionSettings_[slot].algorithm,
                                        screenReflectionProducer(slot),
                                        screenReflectionFallback(slot),
                                        screenReflectionTemporalPrepared(),
                                        reflectionHistoryValid_[slot],
                                        reflectionHistoryPreparation_,
                                        reflectionHistorySubmission_,
                                        reflectionInputSubmissions_[slot],
                                        reflectionMotionUvOffsets_[slot],
                                        reflectionOwnedMotion_ != nullptr,
                                        reflectionReprojection_ ? reflectionReprojection_->byteSize() : 0,
                                        reflectionPreparation_,
                                        projectedReflections_ ? projectedReflections_->levels()
                                        : screenReflections_  ? screenReflections_->levels()
                                                              : 0,
                                        extent.width,
                                        extent.height,
                                        projectedReflections_ ? projectedReflections_->imageByteBudget()
                                        : screenReflections_  ? screenReflections_->imageByteBudget()
                                                              : 0};
    const Report::Raster raster{
        snapshotMultisampling_.get(),
        static_cast<unsigned>(rasterizationSamples_),
        outlineProjection_.get(),
        renderSettings_->shadowDistance,
        cascadeSplits_,
        sizeof(UniformBufferObject),
        referenceCameraPrepared_,
        bool(referenceCamera_),
        referenceCamera_ && (referenceProjectedSurface_ || renderSettings_->outline.silhouetteWidthPixels > 0),
        scene_.viewFog,
        viewFog_ != nullptr,
        viewFog_ ? viewFog_->match : FogViewMatch::Disabled,
        objectShadowPrepared_,
        objectShadowPrepared_ && rhi_->supportsExactDepthBias(),
        objectShadowAtlas_ ? objectShadowAtlas_->depthBytes() : 0,
        platformPrepared_};
    const Report::Materials materials{materialTable_, materialPixelPool_.get(), loadTimings_,
                                      decodedMaterialPixelBytes_, kTextureBindingLayoutVersion};
    json << "  \"staticOpaqueHits\": " << staticDraws_.opaqueHits() << ",\n"
         << "  \"staticShadowHits\": " << staticDraws_.shadowHits() << ",\n";
    Report::appendCaptureManifestFields(json, geometry, lighting, stats, frame, reflection, raster, materials,
                                        playback_.clip());
}

void CharacterSceneRenderer::onAnimationKey(int key, int action) {
    playback_.onKey(key, action, sceneMeshes_.front().animations);
}

} // namespace azurerender
