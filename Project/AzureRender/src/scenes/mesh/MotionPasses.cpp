#include "scenes/mesh/SkinningAndCullingFeature.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/OutlineResources.hpp"
#include "render/MotionVectorTarget.hpp"

namespace azurerender {
void SkinningAndCullingFeature::prepareTemporalFrame(const SceneFrameData& frame) {
    const auto sampling = skin_.motion.prepareView(
        {frame.swapchainWidth, frame.swapchainHeight, view_.temporalSceneGeneration,
         static_cast<std::uint64_t>(frame.camera.source), view_.projectionMatrix, view_.viewMatrix,
         view_.settings->grade.exposureEv, view_.settings->antiAliasing == 3},
        view_.state.temporalFrame);
    view_.samplingProjectionMatrix = sampling.projection;
    view_.samplingJitter = sampling.jitter;
}

void SkinningAndCullingFeature::initializeMotion(const RenderContext& context, MotionVectorTarget* owned) {
    skin_.motion.initialize(*device_.rhi, *device_.allocator,
                            {context.motionOutput, owned, bindings_.shaderDirectory, inventory_.materials.size(),
                             static_cast<unsigned>(mesh::kMaxFramesInFlight), bindings_.sampling.needsEllipse(),
                             context.faceCullingEnabled, context.depthTestEnabled});
}

void SkinningAndCullingFeature::prepareMotion() {
    if (!skin_.motion.enabled() || !skin_.snapshot) return;
    const auto mesh = [this](std::size_t key) -> const LoadedAsset& { return inventory_.meshes.at(key); };
    const auto pose = [&poses = skin_.instancePoses](std::size_t index) {
        const auto& source = poses.at(index);
        if (!source.pose) throw std::invalid_argument("Missing motion pose");
        return SceneMotionPass::Pose{*source.pose, source.morph};
    };
    skin_.motion.prepare({*skin_.snapshot, *inventory_.gpu, inventory_.materials, inventory_.loadedBindPoses,
                          skin_.morphGpuMeshes, SceneMotionPass::Lookup<const LoadedAsset&>(mesh),
                          SceneMotionPass::Lookup<SceneMotionPass::Pose>(pose)},
                         {static_cast<unsigned>(view_.currentFrame),
                          skin_.instanceBuffers.at(view_.currentFrame),
                          skin_.jointBuffers.at(view_.currentFrame),
                          skin_.morphWeightBuffers.at(view_.currentFrame),
                          skin_.morphTargetBuffer,
                          outline_.projectionEnabled ? outline_.projection.get() : nullptr,
                          {outline_.masks[view_.currentFrame].view, outline_.masks[view_.currentFrame].sampler},
                          view_.cameraPosition,
                          skin_.snapshot->draw.material});
}

void SkinningAndCullingFeature::declareMotionInputs(RenderGraph& graph, RenderGraph::PassId pass,
                                                    const RenderContext& context,
                                                    const CharacterGeometryBindings& geometry,
                                                    std::optional<CharacterResource> outlineMaskResource) const {
    graph.use(pass, geometry.instanceData, RenderGraphUsage::VertexStorage, false);
    graph.use(pass, geometry.joints, RenderGraphUsage::VertexStorage, false);
    graph.use(pass, geometry.morphTargets, RenderGraphUsage::VertexStorage, false);
    graph.use(pass, geometry.morphWeights, RenderGraphUsage::VertexStorage, false);
    if (outlineMaskResource) graph.use(pass, *outlineMaskResource, RenderGraphUsage::Sampled, false);
    if (outline_.projectionEnabled)
        graph.use(pass, mesh::importHostStorage(graph, "character-motion-outline", outline_.projection->buffer()),
                  RenderGraphUsage::VertexStorage, false);
    graph.use(pass,
              mesh::importHostStorage(graph, "character-previous-poses",
                                      skin_.motion.encoder().previous(context.currentFrame)),
              RenderGraphUsage::VertexStorage, false);
    for (std::uint32_t key = 0; key < inventory_.meshResourceCount(); ++key) {
        graph.use(pass, geometry.indices[key], RenderGraphUsage::IndexBuffer, false);
        if (!bindings_.computeSkinningEnabled)
            graph.use(pass, geometry.vertices[key], RenderGraphUsage::VertexBuffer, false);
        else {
            rhi::BufferBarrierDesc initial;
            const auto& source = inventory_.gpu->at(key).vertices;
            initial.buffer = source.buffer;
            initial.size = source.size;
            initial.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
            initial.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            graph.use(pass, graph.importBuffer("character-motion-base-" + std::to_string(key), initial),
                      RenderGraphUsage::VertexBuffer, false);
        }
    }
}

void SkinningAndCullingFeature::declareStagePasses(RenderFeatureStage phase, RenderGraph& graph,
                                                   const SceneGraphResources& resources, const RenderContext& context,
                                                   RenderGraphBlackboard& board) {
    if (phase == RenderFeatureStage::ComputePrepass)
        declarePasses(graph, resources, context, board);
    else if (phase == RenderFeatureStage::OpaqueScene)
        declareMotionOutput(graph, resources, context, board.require(characterGeometry),
                            mesh::optionalResource(board, characterOutline));
}

void SkinningAndCullingFeature::declareMotionOutput(RenderGraph& graph, const SceneGraphResources& resources,
                                                    const RenderContext& context,
                                                    const CharacterGeometryBindings& geometry,
                                                    std::optional<CharacterResource> outlineMaskResource) {
    const auto& frozenContext = geometry.context;
    if (skin_.motion.enabled() && context.motionOutput) {
        if (resources.motion == UINT32_MAX || resources.motionSurfaceDepth == UINT32_MAX)
            throw std::invalid_argument("Motion-enabled renderer requires imported view outputs");
        const auto pass = graph.addCommandPass(
            "character-motion",
            [this, frozenContext, draws = skin_.motion.draws()](rhi::ICommandRecorder& commands) {
                skin_.motion.encoder().record(commands, frozenContext->currentFrame, frozenContext->imageIndex,
                                              frozenContext->renderExtent, draws);
            });
        declareMotionInputs(graph, pass, context, geometry, outlineMaskResource);
        graph.attachment(pass, resources.depth, RenderGraphUsage::DepthReadAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        graph.attachment(pass, resources.motion, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        graph.attachment(pass, resources.motionSurfaceDepth, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
}

} // namespace azurerender
