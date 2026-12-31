#include "scenes/CharacterSceneRenderer.hpp"
#include "render/scene_passes/SceneDiagnostics.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "scenes/mesh/MeshPrograms.hpp"
#include "scenes/mesh/MeshAssetLoader.hpp"
#include "scenes/mesh/MeshCapture.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <limits>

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
    programs_->invalidateHistory();
    return true;
}

bool CharacterSceneRenderer::acceptsStudioLight(const SkySettings& sky) const {
    return loader_->acceptsStudioLight(sky);
}

void CharacterSceneRenderer::replaceStudioLight(const SkySettings& sky, const EnvironmentImage& image) {
    loader_->replaceStudioLight(sky, image);
    programs_->invalidateHistory();
}

void CharacterSceneRenderer::onSwapchainRecreate(const RenderContext& context) {
    programs_->resizeTargets(context, mesh::TargetChange::Swapchain);
}

void CharacterSceneRenderer::onViewportResize(const RenderContext& context) {
    programs_->resizeTargets(context, mesh::TargetChange::Viewport);
}

void CharacterSceneRenderer::updateFrame(const SceneFrameData& frame) {
    frame_->prepare(frame);
}

void CharacterSceneRenderer::onFrameSubmitted(std::uint64_t submission) noexcept {
    const bool advanced = data_->geometry.motion.submit(submission, data_->view.state.temporalFrame);
    features_->frames.submitted(submission, advanced);
}

void CharacterSceneRenderer::onFrameAbandoned() noexcept {
    data_->geometry.motion.abandon(data_->view.state.temporalFrame);
    features_->frames.abandoned();
}

void CharacterSceneRenderer::onUnload(const RenderContext& context) {
    loader_->cancel();
    programs_->invalidateHistory();
    features_->frames = {};
    if (data_->device.rhi && data_->device.allocator) {
        programs_->releaseView(context);
        loader_->releaseAssets();
    }
    data_->device.preparationWorkers = nullptr;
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
