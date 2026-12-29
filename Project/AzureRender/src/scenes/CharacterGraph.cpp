#include "scenes/CharacterSceneRenderer.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"

namespace azurerender {
void mesh::MeshFeatureSet::select(const MeshFeatureSelection& selection) {
    active.clear();
    active.push_back(&geometry);
    if (selection.shadows) active.push_back(&shadows);
    // Equal events follow producer order. The motion mask precedes SSR.
    if (selection.outline) active.push_back(&outline);
    if (selection.reflections) active.push_back(&reflections);
    if (selection.depthOnly)
        active.push_back(&depth);
    else
        active.push_back(&surfaces);
}

void mesh::MeshFeatureSet::attachTargets(const RenderContext& context, MeshResources& data) {
    if (data.view.features.shadows) shadows.attach(context);
    if (data.view.features.outline) outline.attach(context);
    if (!data.view.features.depthOnly) {
        data.bindings.fallbacks.initialize(data.device, !data.view.features.shadows);
        surfaces.attach(context);
        if (data.view.features.reflections) reflections.attach(context);
        surfaces.bindReflections(context);
    }
}

void mesh::MeshFeatureSet::detachTargets(const RenderContext& context, MeshResources& data) {
    data.lighting.fog.reset();
    data.geometry.motion.releaseTarget();
    if (data.view.features.reflections) reflections.detach(context);
    if (!data.view.features.depthOnly) surfaces.detach(context);
    if (data.view.features.shadows) shadows.detach(context);
    if (data.view.features.outline) outline.detach(context);
    data.bindings.descriptors.reset();
    if (!data.view.features.depthOnly) data.bindings.fallbacks.reset(data.device);
    geometry.detach(context);
}

const std::vector<IExecutableRenderFeature*>* CharacterSceneRenderer::sceneFeatures() const noexcept {
    return &features_->active;
}

void CharacterSceneRenderer::retireLocalRead(unsigned slot, rhi::LocalReadReport& report) {
    if (data_->view.features.outline) features_->outline.retireLocalRead(slot, report);
}

void CharacterSceneRenderer::registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                                            const RenderContext& context) {
    RenderGraphBlackboard board;
    registerViewPasses(graph, resources, context, board);
}

void CharacterSceneRenderer::registerViewPasses(RenderGraph& graph, const SceneGraphResources& resources,
                                                const RenderContext& context, RenderGraphBlackboard& board) {
    schedule_.declare(*this, graph, resources, context, board);
}

void CharacterSceneRenderer::registerStagePasses(RenderFeatureStage stage, RenderGraph& graph,
                                                 const SceneGraphResources& resources, const RenderContext& context,
                                                 RenderGraphBlackboard& board) {
    schedule_.declare(*this, graph, resources, context, board, stage);
}

} // namespace azurerender
