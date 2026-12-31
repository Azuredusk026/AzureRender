#include "scenes/mesh/MeshPrograms.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

namespace azurerender::mesh {
void MeshPrograms::releaseView(const RenderContext& context) {
    if (data_.view.features.depthOnly)
        features_.depth.detach(context);
    else
        releaseGraphicsPipelines();
    features_.detachTargets(context, data_);
    releaseBindings();
}

void MeshPrograms::invalidateHistory() noexcept {
    data_.surface.staticDraws.invalidate();
    data_.geometry.motion.clearHistory(data_.view.state.temporalFrame);
    data_.surface.referencePass.abandon();
    if (data_.view.features.reflections) features_.reflections.onFrameAbandoned();
    data_.view.samplingJitter = {};
}

bool MeshPrograms::retainPass(const RenderContext& context) {
    const auto& selected = data_.view.features;
    // A viewport resize can cross an attachment format or memory limit.
    if ((selected.shadows && data_.shadows.historyCapable) ||
        (selected.reflections && !features_.reflections.canReusePass(context)) ||
        !features_.surfaces.canReusePass(context))
        return false;

    features_.geometry.resize(context);
    if (selected.outline) features_.outline.resize(context);
    features_.surfaces.resize(context);
    // A new multisample pass can still be required when the requested
    // sample count and attachment formats have not changed.
    return features_.surfaces.compatiblePass();
}

void MeshPrograms::rebuildColorTargets(const RenderContext& context) {
    const auto& selected = data_.view.features;
    releaseGraphicsPipelines();
    if (selected.reflections) features_.reflections.detach(context);
    features_.surfaces.detach(context);
    features_.geometry.resize(context);
    if (selected.shadows) features_.shadows.resize(context);
    if (selected.outline) features_.outline.resize(context);
    features_.surfaces.attach(context);
    if (selected.reflections) features_.reflections.attach(context);
    features_.surfaces.bindReflections(context);
}

void MeshPrograms::resizeTargets(const RenderContext& context, TargetChange change) {
    const auto& selected = data_.view.features;
    if (!(MeshFeatureSelection::from(context.rendererProfile) == selected))
        throw std::invalid_argument("Changing mesh features requires reloading the view");
    if (selected.shadows) data_.shadowBinding().requireCompatible(context);

    invalidateHistory();
    data_.geometry.motion.releaseTarget();
    if (context.renderSettings) data_.view.setSettings(*context.renderSettings);
    data_.view.renderWidth = context.renderExtent.width;
    if (selected.depthOnly) {
        features_.geometry.resize(context);
        features_.depth.resize(context);
        return;
    }

    const bool viewport = change == TargetChange::Viewport;
    if (viewport && selected.outline) features_.outline.releaseLocalTargets();
    const bool retained = viewport && retainPass(context);
    if (!retained) rebuildColorTargets(context);
    rebuildSceneBindings();
    if (!retained) createGraphicsPipeline(context);
    features_.geometry.initializeMotion(context, data_.reflection.ownedMotion.get());
    if (retained)
        RuntimeDiagnostics::instance().info("render", "Scene pipelines retained on viewport resize: samples=" +
                                                          std::to_string(data_.view.rasterizationSamples));
}
} // namespace azurerender::mesh
