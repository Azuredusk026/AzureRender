#include "scenes/mesh/OpaqueAndTransparentFeature.hpp"
#include "scenes/mesh/MeshLighting.hpp"

namespace azurerender {
void OpaqueAndTransparentFeature::declareStagePasses(RenderFeatureStage phase, RenderGraph& graph,
                                                     const SceneGraphResources& resources,
                                                     const RenderContext& context, RenderGraphBlackboard& board) {
    if (phase == RenderFeatureStage::ComputePrepass) {
        declareSurfaceInputs(graph, resources, context, board);
        surface_.staticOpaqueDeclared = false;
        board.publish(reuseShadowDepth,
                      prepareStaticDraws(context, graph.resources().at(resources.shadow).previousDepthSubmission));
    } else if (phase == RenderFeatureStage::SkyAtmosphere) {
        declareSnapshot(graph, resources, context, board);
    } else if (phase == RenderFeatureStage::OpaqueScene) {
        declarePasses(graph, resources, context, board);
    }
}

void OpaqueAndTransparentFeature::declareSurfaceInputs(RenderGraph& graph, const SceneGraphResources& resources,
                                                       const RenderContext& context, RenderGraphBlackboard& board) {
    const auto jointResource = board.require(characterGeometry).joints;
    const auto lightResource =
        mesh::importHostStorage(graph, "character-lights", lighting_.lightBuffers[context.currentFrame]);
    if (lighting_.fog)
        lighting_.fog->declarePasses(graph, resources, context, board);
    else
        board.publish(characterFog, CharacterFogOutputs{});
    const auto clusterHeaderResource = mesh::importHostStorage(
        graph, "character-cluster-headers", lighting_.clusterHeaderBuffers[context.currentFrame]);
    const auto clusterIndexResource = mesh::importHostStorage(graph, "character-cluster-indices",
                                                              lighting_.clusterIndexBuffers[context.currentFrame]);

    std::optional<RenderGraph::ResourceId> gpuTransparentResource;
    if (const auto ticket = surface_.gpuTransparentTickets[context.currentFrame]) {
        auto* owner = surface_.gpuTransparentSort.get();
        const auto& buffer = owner->indices(context.currentFrame);
        rhi::BufferBarrierDesc initial{};
        initial.buffer = buffer.buffer;
        initial.size = buffer.size;
        initial.dstStageMask = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
        initial.dstAccessMask = VK_ACCESS_INDEX_READ_BIT;
        gpuTransparentResource = graph.importBuffer("transparent-sorted-indices", initial);
        const auto pass =
            graph.addCommandPass("character-transparent-prepare", [owner, ticket](rhi::ICommandRecorder& commands) {
                owner->record(commands, *ticket);
            });
        graph.use(pass, jointResource, RenderGraphUsage::Storage, false);
        graph.use(pass, *gpuTransparentResource, RenderGraphUsage::Storage, true);
    } else if (!surface_.oitIndexBuffers.empty() && surface_.oitIndexBuffers[context.currentFrame].buffer) {
        const auto& buffer = surface_.oitIndexBuffers[context.currentFrame];
        rhi::BufferBarrierDesc initial{};
        initial.buffer = buffer.buffer;
        initial.size = buffer.size;
        initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
        initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        gpuTransparentResource = graph.importBuffer("transparent-sorted-indices", initial);
    }
    std::optional<CharacterResource> grid;
    if (!lighting_.grids.empty())
        grid =
            mesh::importHostStorage(graph, "character-irradiance-grid", lighting_.grids.at(context.currentFrame));
    board.publish(sceneBuffers, CharacterSceneBuffers{lightResource, clusterHeaderResource, clusterIndexResource,
                                                      gpuTransparentResource, grid});
}
} // namespace azurerender
