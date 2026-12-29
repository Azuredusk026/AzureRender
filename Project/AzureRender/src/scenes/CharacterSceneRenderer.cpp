#include "scenes/CharacterSceneRenderer.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/IrradianceClipmapGpu.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/RenderSettings.hpp"
#include "render/ViewFogBindingJson.hpp"
#include "rhi/VulkanRhi.hpp"
#include "scenes/CharacterProgramOptions.hpp"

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

std::optional<SceneReferenceDepthCapture> CharacterSceneRenderer::readReferenceSceneDepth() const {
    return surface_.referencePass.read();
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
        "render", "Optional resources: faceSdfTextures=" + std::to_string(inventory_.materials.faceSdfCount()) +
                      ", showcasePlatform=" + (inventory_.platformPrepared ? "true" : "false"));
}

bool CharacterSceneRenderer::prepareLoad(const RenderContext& context, double budgetMs) {
    const auto start = std::chrono::steady_clock::now();
    if (!loadInitialized_) {
        loadInitialized_ = true;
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
    inventory_.materials.finish();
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
                if (context.preparationWorkers && dynamic_cast<rhi::VulkanRhi*>(device_.rhi)) {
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
    if (!view_.features.depthOnly) skinningFeature_.initializeMotion(*graphicsPreparationContext_, reflection_.ownedMotion.get());
    buildSceneState();
    view_.setSettings(*graphicsPreparationContext_->renderSettings);
    graphicsPreparationContext_.reset();
    return true;
}

bool CharacterSceneRenderer::reuseScene(const RenderContext& context) {
    if (!(mesh::MeshFeatureSelection::from(context.rendererProfile) == view_.features)) return false;
    if (view_.features.shadows && !shadowBinding().matches(context)) return false;
    if (!view_.features.depthOnly && !surface_.referencePass.compatible(mesh::SurfaceResources::referenceDemand(context), context.referenceObjectVisibilityNumerics))
        return false;
    if (view_.features.shadows && !shadows_.objectShadowPrepared &&
        std::any_of(context.scene.nodes.begin(), context.scene.nodes.end(),
                    [](const auto& node) { return node.objectShadow && node.objectShadow->enabled; }))
        return false;
    if (view_.scene.reflectionProbe.texture != context.scene.reflectionProbe.texture) return false;
    if (view_.scene.reflectionProbe.field.has_value() != context.scene.reflectionProbe.field.has_value()) return false;
    if (view_.scene.reflectionProbe.field && view_.scene.reflectionProbe.field->gpuRows({1, 1, 0, 0}, false) !=
                                            context.scene.reflectionProbe.field->gpuRows({1, 1, 0, 0}, false))
        return false;
    if (view_.scene.irradianceVolume.asset != context.scene.irradianceVolume.asset ||
        view_.scene.irradianceVolume.variants != context.scene.irradianceVolume.variants)
        return false;
    if (nlohmann::json(view_.scene.viewFog) != nlohmann::json(context.scene.viewFog)) return false;
    if (context.renderSettings->faceSdfFeature != inventory_.faceSdfPrepared ||
        context.renderSettings->showcasePlatformFeature != inventory_.platformPrepared)
        return false;
    const scene::ResourceLayout layout(context.scene);
    if (scene::ResourceLayout(view_.scene).keys != layout.keys) return false;
    auto identities = layout.identities;
    const auto plane = view_.features.reflections ? PlanarReflectionView::select(context.scene) : std::nullopt;
    if (plane != reflection_.planarIndex) return false;
    if (plane && context.scene.nodes[*plane].renderComponents->get<scene::PlanarReflector>()->resolutionScale
              != view_.scene.nodes[*plane].renderComponents->get<scene::PlanarReflector>()->resolutionScale)
        return false;
    auto light = view_.features.depthOnly ? nullptr : SceneIndirectLight::create(context.scene);
    if (bool(lighting_.indirectLight) != bool(light) || (light && light->rows().size() != lighting_.indirectLight->rows().size()))
        return false;
    reflection_.planarSources.reset(context.scene, plane);
    lighting_.indirectLight = std::move(light);
    view_.scene = context.scene;
    inventory_.loadedResourceMeshKeys = std::move(identities);
    skin_.cachedMeshFrameInfo.clear();
    skin_.cachedNodeLayoutValid = false;
    surface_.transparentMeshCacheValid = false;
    ++view_.temporalSceneGeneration;
    invalidateTemporalHistory();
    return true;
}

void CharacterSceneRenderer::onSwapchainRecreate(const RenderContext& context) {
    if (!(mesh::MeshFeatureSelection::from(context.rendererProfile) == view_.features))
        throw std::invalid_argument("Changing mesh features requires reloading the view");
    if (view_.features.shadows) shadowBinding().requireCompatible(context);
    invalidateTemporalHistory();
    skin_.motion.releaseTarget();
    if (context.renderSettings) view_.setSettings(*context.renderSettings);
    view_.renderWidth = context.renderExtent.width;
    if (view_.features.depthOnly) {
        skinningFeature_.resize(context);
        depthOnly_.resize(context);
        return;
    }
    // The pass or an optional attachment contract has changed.
    releaseGraphicsPipelines();
    if (view_.features.reflections) reflectionFeature_.detach(context);
    surfaces_.detach(context);
    skinningFeature_.resize(context);
    if (view_.features.shadows) shadowFeature_.resize(context);
    if (view_.features.outline) outlineFeature_.resize(context);
    surfaces_.attach(context);
    if (view_.features.reflections) reflectionFeature_.attach(context);
    surfaces_.bindReflections(context);
    rebuildSceneBindings();
    createGraphicsPipeline(context);
    skinningFeature_.initializeMotion(context, reflection_.ownedMotion.get());
}

void CharacterSceneRenderer::onViewportResize(const RenderContext& context) {
    if (!(mesh::MeshFeatureSelection::from(context.rendererProfile) == view_.features))
        throw std::invalid_argument("Changing mesh features requires reloading the view");
    if (view_.features.shadows) shadowBinding().requireCompatible(context);
    if (view_.features.depthOnly) {
        onSwapchainRecreate(context);
        return;
    }
    // Optional targets can choose different attachment formats or become available
    // under a different pixel budget. Re-evaluate their full resource profile.
    if (view_.features.outline) outlineFeature_.releaseLocalTargets();
    if ((!outline_.localPass && context.sceneRenderPass != bindings_.sampling.renderPass()) ||
        context.rasterizationSamples != view_.rasterizationSamples ||
        bool(surface_.snapshotMultisampling) != (context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT) ||
        surface_.surfaceRadianceCapable || shadows_.historyCapable || surface_.referencePass.ready() ||
        surface_.referencePass.hasObjects() || mesh::SurfaceResources::referenceDemand(context).depth || mesh::SurfaceResources::referenceDemand(context).objects ||
        reflection_.planar || reflection_.screenReflectionPrepared() ||
        (view_.features.reflections && context.renderSettings && context.renderSettings->screenSpaceReflection.enabled) ||
        surfaces_.snapshotSurfaceFormat(context) != surface_.surfaceFormat) {
        onSwapchainRecreate(context);
        return;
    }
    invalidateTemporalHistory();
    skin_.motion.releaseTarget();
    if (context.renderSettings) view_.setSettings(*context.renderSettings);
    view_.renderWidth = context.renderExtent.width;
    skinningFeature_.resize(context);
    if (view_.features.outline) outlineFeature_.resize(context);
    surfaces_.resize(context);
    if (!surfaces_.compatiblePass()) {
        onSwapchainRecreate(context);
        return;
    }
    rebuildSceneBindings();
    skinningFeature_.initializeMotion(context, reflection_.ownedMotion.get());
    RuntimeDiagnostics::instance().info(
        "render", "Scene pipelines retained on viewport resize: samples=" + std::to_string(view_.rasterizationSamples));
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
    loadJobs_.clear();
    loadInitialized_ = false;
    features_.clear();
    if (device_.rhi && device_.allocator) destroyResources(context);
    surface_.transparencyScratch = {};
    surface_.transparentTopologies.clear();
    device_.preparationWorkers = nullptr;
    lighting_.clusteredLightGrid.reset();
    inventory_.faceSdfHeadNode.reset();
}

void CharacterSceneRenderer::appendHudText(std::ostringstream& text) const {
    SceneDiagnostics::appendHudText(
        text, {inventory_.meshes.front(), view_.playback.clipForMesh(0, inventory_.meshes.front().animations.size()), view_.playback.seconds, view_.playback.playing});
}

const RendererSceneState* CharacterSceneRenderer::sceneState() const noexcept {
    return &view_.state;
}

void CharacterSceneRenderer::appendCaptureManifestFields(std::ostream& json) const {
    using Report = SceneDiagnostics;
    const auto slot = static_cast<unsigned>(view_.currentFrame);
    std::vector<Report::Mesh> meshes;
    meshes.reserve(inventory_.meshes.size() - 1);
    for (std::size_t key = 1; key < inventory_.meshes.size(); ++key)
        meshes.push_back({inventory_.meshes[key], inventory_.materials.range(key).first});
    const Report::Geometry geometry{inventory_.meshes.front(), meshes, skin_.sceneInstances, skin_.snapshot.get()};
    const Report::Lighting lighting{surface_.surfaceRadiance.get(),
                                    surface_.radianceSelection,
                                    kSurfaceRadianceFrameSelection && kSurfaceRadianceDiagnostics ? 32U : 1U,
                                    surface_.singlePassOpaquePrepared,
                                    surface_.singlePassOpaqueActive,
                                    surface_.opaqueRadiance != nullptr,
                                    surface_.opaqueRadianceActive,
                                    surface_.opaqueRadiance ? surface_.opaqueRadiance->buffer(0).size * mesh::kMaxFramesInFlight : 0,
                                    shadows_.history.get(),
                                    shadows_.historyRequests,
                                    shadows_.historyEligible,
                                    shadows_.historyHits};
    std::uint64_t vertices = 0, bytes = 0;
    if (bindings_.computeSkinningEnabled) {
        for (const auto& buffer : skin_.skinnedVertexBuffers) bytes += buffer.size;
        for (const auto& dispatch : skin_.dispatches)
            vertices += std::uint64_t(dispatch.parameters.vertexCount) * dispatch.parameters.instanceCount;
    }
    const auto& bounds = shadows_.bounds.at(slot);
    const auto& sort = surface_.gpuTransparentTickets[slot];
    const Report::GeometryStats stats{
        inventory_.loadedResourceMeshKeys.size(),
        view_.transforms.statistics(),
        inventory_.loadedBindPoses.size(),
        skin_.bindPoseCachedCopies,
        skin_.bindPoseSharedInstances,
        bindings_.computeSkinningEnabled ? skin_.dispatches.size() : 0,
        vertices,
        bytes,
        bindings_.computeSkinningEnabled ? skin_.staticSkinningOutputs.at(slot).reusedCount() : 0,
        bindings_.computeSkinningEnabled ? skin_.staticSkinningOutputs.at(slot).reusedVertexCount() : 0,
        bounds ? bounds->tilesPerGroup() : 0,
        sort.has_value(),
        surface_.gpuTransparentSort ? surface_.gpuTransparentSort->bytes() : 0,
        sort ? sort->vertexCount : 0,
        surface_.gpuTransparentFallback,
        skin_.jointCapacity,
        skin_.vertexCapacity};
    const Report::Frame frame{slot,
                              skin_.occlusion,
                              skin_.motion,
                              view_.materialFrame(skin_.motion.enabled()).temporalSamples,
                              bindings_.sampling,
                              view_.qaIsolationMode,
                              view_.scene.irradianceVolume.sampling,
                              lighting_.irradianceClipmapActive,
                              !lighting_.irradianceVariants.empty(),
                              !lighting_.irradianceVolume.cells.empty()};
    const auto extent = reflection_.screenReflectionPrepared() ? reflection_.screenReflectionOutput(0).extent : VkExtent2D{};
    const Report::Reflection reflection{surface_.surfaceFormat == VK_FORMAT_R32G32B32A32_SFLOAT,
                                        reflection_.screenReflectionPrepared(),
                                        reflection_.active[slot],
                                        reflection_.shadingActive[slot],
                                        reflection_.projectedReflections != nullptr,
                                        reflection_.settings[slot].algorithm,
                                        reflectionFeature_.screenReflectionProducer(slot),
                                        reflectionFeature_.screenReflectionFallback(slot),
                                        reflection_.screenReflectionTemporalPrepared(),
                                        reflection_.historyValid[slot],
                                        reflection_.historyPreparation,
                                        reflection_.historySubmission,
                                        reflection_.inputSubmissions[slot],
                                        reflection_.motionUvOffsets[slot],
                                        reflection_.ownedMotion != nullptr,
                                        reflection_.reprojection ? reflection_.reprojection->byteSize() : 0,
                                        reflection_.preparation,
                                        reflection_.projectedReflections ? reflection_.projectedReflections->levels()
                                        : reflection_.screenReflections  ? reflection_.screenReflections->levels()
                                                              : 0,
                                        extent.width,
                                        extent.height,
                                        reflection_.projectedReflections ? reflection_.projectedReflections->imageByteBudget()
                                        : reflection_.screenReflections  ? reflection_.screenReflections->imageByteBudget()
                                                              : 0};
    const Report::Raster raster{
        surface_.snapshotMultisampling.get(),
        static_cast<unsigned>(view_.rasterizationSamples),
        outline_.projection.get(),
        view_.settings->shadowDistance,
        shadows_.cascadeSplits,
        sizeof(mesh::UniformBufferObject),
        surface_.referenceCameraPrepared,
        bool(surface_.referenceCamera),
        surface_.referenceCamera && (surface_.referenceProjectedSurface || view_.settings->outline.silhouetteWidthPixels > 0),
        view_.scene.viewFog,
        lighting_.fog != nullptr,
        lighting_.fog ? lighting_.fog->match : FogViewMatch::Disabled,
        shadows_.objectShadowPrepared,
        shadows_.objectShadowPrepared && device_.rhi->supportsExactDepthBias(),
        shadows_.objectAtlas ? shadows_.objectAtlas->depthBytes() : 0,
        inventory_.platformPrepared};
    const Report::Materials materials{inventory_.materials, inventory_.pixels.get(), loadTimings_,
                                      decodedMaterialPixelBytes_, mesh::kTextureBindingLayoutVersion};
    json << "  \"staticOpaqueHits\": " << surface_.staticDraws.opaqueHits() << ",\n"
         << "  \"staticShadowHits\": " << surface_.staticDraws.shadowHits() << ",\n";
    Report::appendCaptureManifestFields(json, geometry, lighting, stats, frame, reflection, raster, materials,
                                        view_.playback.clipForMesh(0, inventory_.meshes.front().animations.size()));
}

} // namespace azurerender
