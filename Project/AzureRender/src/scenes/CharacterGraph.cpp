#include "scenes/CharacterSceneRenderer.hpp"

namespace azurerender {
void CharacterSceneRenderer::selectFeatures(const RendererProfile* profile) {
    view_.features = mesh::MeshFeatureSelection::from(profile);
    features_.clear();
    features_.push_back(&skinningFeature_);
    if (view_.features.shadows) features_.push_back(&shadowFeature_);
    // Equal events follow producer order. The motion mask precedes SSR.
    if (view_.features.outline) features_.push_back(&outlineFeature_);
    if (view_.features.reflections) features_.push_back(&reflectionFeature_);
    if (view_.features.depthOnly) features_.push_back(&depthOnly_);
    else features_.push_back(&surfaces_);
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
                                                 const SceneGraphResources& resources,
                                                 const RenderContext& context, RenderGraphBlackboard& board) {
    schedule_.declare(*this, graph, resources, context, board, stage);
}

} // namespace azurerender
