#include "scenes/CharacterSceneRenderer.hpp"

namespace azurerender {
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
