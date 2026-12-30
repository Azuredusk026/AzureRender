#include "scenes/CharacterSceneRenderer.hpp"
#include "render/scene_passes/SceneDiagnostics.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "scenes/mesh/MeshPrograms.hpp"
#include "scenes/mesh/MeshAssetLoader.hpp"
#include "scenes/mesh/MeshCapture.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <limits>
#include <stdexcept>

namespace azurerender {

std::optional<SceneReferenceDepthCapture> CharacterSceneRenderer::readReferenceSceneDepth() const {
    return data_->surface.referencePass.read();
}

CharacterSceneRenderer::CharacterSceneRenderer(bool localLighting)
    : localLighting_(localLighting), data_(std::make_unique<mesh::MeshResources>()),
      features_(std::make_unique<mesh::MeshFeatureSet>(*data_)),
      programs_(std::make_unique<mesh::MeshPrograms>(*data_, *features_, localLighting)),
      frame_(std::make_unique<mesh::MeshFrameBuilder>(*data_, *features_, localLighting)),
      loader_(std::make_unique<mesh::MeshAssetLoader>(*data_, *features_, *programs_, *frame_)) {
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
        "render",
        "Optional resources: faceSdfTextures=" + std::to_string(data_->inventory.materials.faceSdfCount()) +
            ", showcasePlatform=" + (data_->inventory.platformPrepared ? "true" : "false"));
}

bool CharacterSceneRenderer::prepareLoad(const RenderContext& context, double budgetMs) {
    return loader_->prepare(context, budgetMs);
}

bool CharacterSceneRenderer::reuseScene(const RenderContext& context) {
    if (!loader_->reuse(context)) return false;
    invalidateTemporalHistory();
    return true;
}

bool CharacterSceneRenderer::acceptsStudioLight(const SkySettings& sky) const {
    return loader_->acceptsStudioLight(sky);
}

void CharacterSceneRenderer::replaceStudioLight(const SkySettings& sky, const EnvironmentImage& image) {
    loader_->replaceStudioLight(sky, image);
    invalidateTemporalHistory();
}

void CharacterSceneRenderer::onSwapchainRecreate(const RenderContext& context) {
    if (!(mesh::MeshFeatureSelection::from(context.rendererProfile) == data_->view.features))
        throw std::invalid_argument("Changing mesh features requires reloading the view");
    if (data_->view.features.shadows) data_->shadowBinding().requireCompatible(context);
    invalidateTemporalHistory();
    data_->geometry.motion.releaseTarget();
    if (context.renderSettings) data_->view.setSettings(*context.renderSettings);
    data_->view.renderWidth = context.renderExtent.width;
    if (data_->view.features.depthOnly) {
        features_->geometry.resize(context);
        features_->depth.resize(context);
        return;
    }
    // The pass or an optional attachment contract has changed.
    programs_->releaseGraphicsPipelines();
    if (data_->view.features.reflections) features_->reflections.detach(context);
    features_->surfaces.detach(context);
    features_->geometry.resize(context);
    if (data_->view.features.shadows) features_->shadows.resize(context);
    if (data_->view.features.outline) features_->outline.resize(context);
    features_->surfaces.attach(context);
    if (data_->view.features.reflections) features_->reflections.attach(context);
    features_->surfaces.bindReflections(context);
    programs_->rebuildSceneBindings();
    programs_->createGraphicsPipeline(context);
    features_->geometry.initializeMotion(context, data_->reflection.ownedMotion.get());
}

void CharacterSceneRenderer::onViewportResize(const RenderContext& context) {
    if (!(mesh::MeshFeatureSelection::from(context.rendererProfile) == data_->view.features))
        throw std::invalid_argument("Changing mesh features requires reloading the view");
    if (data_->view.features.shadows) data_->shadowBinding().requireCompatible(context);
    if (data_->view.features.depthOnly) {
        onSwapchainRecreate(context);
        return;
    }
    // Optional targets can choose different attachment formats or become available
    // under a different pixel budget. Re-evaluate their full resource profile.
    if (data_->view.features.outline) features_->outline.releaseLocalTargets();
    if ((!data_->outline.localPass && context.sceneRenderPass != data_->bindings.sampling.renderPass()) ||
        context.rasterizationSamples != data_->view.rasterizationSamples ||
        bool(data_->surface.snapshotMultisampling) != (context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT) ||
        data_->surface.surfaceRadianceCapable || data_->shadows.historyCapable ||
        data_->surface.referencePass.ready() || data_->surface.referencePass.hasObjects() ||
        mesh::SurfaceResources::referenceDemand(context).depth ||
        mesh::SurfaceResources::referenceDemand(context).objects || data_->reflection.planar ||
        data_->reflection.screenReflectionPrepared() ||
        (data_->view.features.reflections && context.renderSettings &&
         context.renderSettings->screenSpaceReflection.enabled) ||
        features_->surfaces.snapshotSurfaceFormat(context) != data_->surface.surfaceFormat) {
        onSwapchainRecreate(context);
        return;
    }
    invalidateTemporalHistory();
    data_->geometry.motion.releaseTarget();
    if (context.renderSettings) data_->view.setSettings(*context.renderSettings);
    data_->view.renderWidth = context.renderExtent.width;
    features_->geometry.resize(context);
    if (data_->view.features.outline) features_->outline.resize(context);
    features_->surfaces.resize(context);
    if (!features_->surfaces.compatiblePass()) {
        onSwapchainRecreate(context);
        return;
    }
    programs_->rebuildSceneBindings();
    features_->geometry.initializeMotion(context, data_->reflection.ownedMotion.get());
    RuntimeDiagnostics::instance().info("render", "Scene pipelines retained on viewport resize: samples=" +
                                                      std::to_string(data_->view.rasterizationSamples));
}

void CharacterSceneRenderer::updateFrame(const SceneFrameData& frame) {
    frame_->begin(frame);
    features_->geometry.buildInstances();
    if (data_->view.features.shadows) features_->shadows.bindInstances();
    features_->geometry.prepare(frame);
    if (data_->view.features.shadows) features_->shadows.prepare(frame);
    if (!data_->view.features.depthOnly) features_->surfaces.prepare(frame);
    const auto occlusion = data_->geometry.occlusion.output(data_->view.currentFrame);
    frame_->buildSceneState();
    data_->view.playback = frame.playback;
    if (data_->view.features.outline) features_->outline.prepare(frame);
    frame_->publishInstanceSnapshot(occlusion, frame);
    if (data_->view.features.depthOnly) {
        features_->depth.prepare(frame);
    } else {
        if (data_->lighting.indirectLight) frame_->prepareLocalTransport(frame);
        if (data_->view.features.reflections) features_->reflections.prepare(frame);
        features_->geometry.prepareMotion();
    }
    data_->bindings.uniforms.upload(frame.currentFrame, data_->view.staticCamera, static_cast<float>(frame.timeSeconds));
}

void CharacterSceneRenderer::invalidateTemporalHistory() noexcept {
    data_->surface.staticDraws.invalidate();
    data_->geometry.motion.clearHistory(data_->view.state.temporalFrame);
    data_->surface.referencePass.abandon();
    if (data_->view.features.reflections) features_->reflections.onFrameAbandoned();
    data_->view.samplingJitter = {};
}

void CharacterSceneRenderer::onFrameSubmitted(std::uint64_t submission) noexcept {
    if (!data_->view.features.depthOnly) features_->surfaces.onFrameSubmitted(submission);
    features_->geometry.onFrameSubmitted(submission);
    if (data_->view.features.shadows) features_->shadows.onFrameSubmitted(submission);
    const bool advanced = data_->geometry.motion.submit(submission, data_->view.state.temporalFrame);
    if (data_->view.features.reflections) {
        if (advanced)
            features_->reflections.onFrameSubmitted(submission);
        else
            features_->reflections.onFrameAbandoned();
    }
}

void CharacterSceneRenderer::onFrameAbandoned() noexcept {
    if (!data_->view.features.depthOnly) features_->surfaces.onFrameAbandoned();
    features_->geometry.onFrameAbandoned();
    if (data_->view.features.shadows) features_->shadows.onFrameAbandoned();
    data_->geometry.motion.abandon(data_->view.state.temporalFrame);
    if (data_->view.features.reflections) features_->reflections.onFrameAbandoned();
}

void CharacterSceneRenderer::onUnload(const RenderContext& context) {
    loader_->cancel();
    invalidateTemporalHistory();
    features_->active.clear();
    if (data_->device.rhi && data_->device.allocator) {
        if (data_->view.features.depthOnly)
            features_->depth.detach(context);
        else
            programs_->releaseGraphicsPipelines();
        features_->detachTargets(context, *data_);
        programs_->releaseBindings();
        loader_->releaseAssets();
    }
    data_->surface.transparencyScratch = {};
    data_->surface.transparentTopologies.clear();
    data_->device.preparationWorkers = nullptr;
    data_->lighting.clusteredLightGrid.reset();
    data_->inventory.faceSdfHeadNode.reset();
}

void CharacterSceneRenderer::appendHudText(std::ostringstream& text) const {
    SceneDiagnostics::appendHudText(
        text, {data_->inventory.meshes.front(),
               data_->view.playback.clipForMesh(0, data_->inventory.meshes.front().animations.size()),
               data_->view.playback.seconds, data_->view.playback.playing});
}

const RendererSceneState* CharacterSceneRenderer::sceneState() const noexcept {
    return &data_->view.state;
}

void CharacterSceneRenderer::appendCaptureManifestFields(std::ostream& json) const {
    mesh::appendMeshCapture(json, *data_, *features_, *loader_);
}

} // namespace azurerender
