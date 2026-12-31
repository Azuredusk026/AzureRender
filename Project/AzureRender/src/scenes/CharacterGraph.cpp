#include "scenes/CharacterSceneRenderer.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include <utility>

namespace azurerender {
void mesh::MeshFeatureSet::select(const MeshFeatureSelection& selection) {
    MeshFramePlan next;
    next.add(geometry, MeshPrepare::Instances);
    if (selection.shadows) next.add(shadows, MeshPrepare::Instances);
    // Equal events follow producer order. The motion mask precedes SSR.
    if (selection.outline) next.add(outline, MeshPrepare::SceneState);
    if (selection.reflections) next.add(reflections, MeshPrepare::Snapshot, MeshHistory::Motion);
    if (selection.depthOnly)
        next.add(depth, MeshPrepare::Snapshot);
    else
        next.add(surfaces, MeshPrepare::Instances);
    frames = std::move(next);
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
    return &features_->frames.features();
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
