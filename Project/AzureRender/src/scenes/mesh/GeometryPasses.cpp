#include "scenes/mesh/SkinningAndCullingFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "render/RenderMath.hpp"
#include "render/SceneGeometryView.hpp"

namespace azurerender {
void CharacterGeometryBindings::use(RenderGraph& graph, RenderGraph::PassId pass, bool instanceDataNeeded) const {
    for (std::size_t key = 0; key < vertices.size(); ++key) {
        graph.use(pass, vertices[key], RenderGraphUsage::VertexBuffer, false);
        graph.use(pass, indices.at(key), RenderGraphUsage::IndexBuffer, false);
    }
    for (auto resource : {joints, morphTargets, morphWeights})
        graph.use(pass, resource, RenderGraphUsage::VertexStorage, false);
    if (instanceDataNeeded) graph.use(pass, instanceData, RenderGraphUsage::VertexStorage, false);
    if (skinned) graph.use(pass, *skinned, RenderGraphUsage::VertexStorage, false);
}

void SkinningAndCullingFeature::declarePasses(RenderGraph& graph, const SceneGraphResources&,
                                              const RenderContext& context, RenderGraphBlackboard& board) {
    const auto frozenContext = std::make_shared<const mesh::MeshRecording>(
        context.deviceContext(), context.viewContext(), static_cast<const RenderFrameBindings&>(context));
    std::vector<RenderGraph::ResourceId> vertexInputs(inventory_.meshResourceCount());
    std::vector<RenderGraph::ResourceId> indexInputs(inventory_.meshResourceCount());
    const auto sourceVertexBuffer = [this](const std::uint32_t meshKey) -> const rhi::GpuBuffer& {
        return inventory_.gpu->at(meshKey).vertices;
    };
    const auto meshIndexBuffer = [this](const std::uint32_t meshKey) -> const rhi::GpuBuffer& {
        return inventory_.gpu->at(meshKey).indices;
    };

    rhi::BufferBarrierDesc jointInitial{};
    jointInitial.buffer = skin_.jointBuffers[context.currentFrame].buffer;
    jointInitial.size = skin_.jointBuffers[context.currentFrame].size;
    jointInitial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
    jointInitial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    const auto jointResource = graph.importBuffer("character-joints", jointInitial);
    const auto morphTargetResource =
        mesh::importHostStorage(graph, "character-morph-targets-v1", skin_.morphTargetBuffer);
    const auto morphWeightResource =
        mesh::importHostStorage(graph, "character-morph-weights", skin_.morphWeightBuffers[context.currentFrame]);
    const auto instanceResource =
        mesh::importHostStorage(graph, "character-instances-v2", skin_.instanceBuffers[context.currentFrame]);
    std::optional<RenderGraph::PassId> skinningPass;
    if (bindings_.computeSkinningEnabled) {
        skinningPass = graph.addCommandPass(
            "character-skinning",
            [this, slot = context.currentFrame, dispatches = skin_.dispatches, ticket = skin_.outputTicket,
             meshCount = inventory_.meshResourceCount()](rhi::ICommandRecorder& commands) {
                for (std::uint32_t meshKey = 0; meshKey < meshCount; ++meshKey)
                    recordComputeSkinningMesh(slot, meshKey, commands, dispatches);
                noteSkinningOutputRecorded(ticket);
            },
            true);
        graph.use(*skinningPass, jointResource, RenderGraphUsage::Storage, false);
        graph.use(*skinningPass, morphTargetResource, RenderGraphUsage::Storage, false);
        graph.use(*skinningPass, morphWeightResource, RenderGraphUsage::Storage, false);
    }

    std::optional<RenderGraph::ResourceId> skinnedResource;
    if (skinningPass) {
        rhi::BufferBarrierDesc initial{};
        initial.buffer = skin_.skinnedVertexBuffers[context.currentFrame].buffer;
        initial.size = skin_.skinnedVertexBuffers[context.currentFrame].size;
        initial.dstStageMask = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
        initial.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        skinnedResource = graph.importBuffer("character-instance-skinned", initial);
        graph.use(*skinningPass, *skinnedResource, RenderGraphUsage::Storage, true);
    }

    for (std::uint32_t meshKey = 0; meshKey < inventory_.meshResourceCount(); ++meshKey) {
        const rhi::GpuBuffer& input = sourceVertexBuffer(meshKey);
        rhi::BufferBarrierDesc vertexInitial{};
        vertexInitial.buffer = input.buffer;
        // Upload owns the whole immutable mesh buffer, independent of its reserved capacity.
        vertexInitial.size = VK_WHOLE_SIZE;
        vertexInitial.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        vertexInitial.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        const auto inputResource =
            graph.importBuffer("character-vertex-source-" + std::to_string(meshKey), vertexInitial);

        vertexInputs[meshKey] = inputResource;

        const rhi::GpuBuffer& indices = meshIndexBuffer(meshKey);
        rhi::BufferBarrierDesc indexInitial{};
        indexInitial.buffer = indices.buffer;
        indexInitial.size = VK_WHOLE_SIZE;
        indexInitial.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        indexInitial.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        indexInputs[meshKey] = graph.importBuffer("character-index-" + std::to_string(meshKey), indexInitial);

        if (skinningPass) {
            graph.use(*skinningPass, inputResource, RenderGraphUsage::Storage, false);
        }
    }

    const auto frozenInstances = skin_.snapshot;
    if (!frozenInstances) throw std::logic_error("Scene passes require a prepared instance snapshot");
    if (frozenInstances->buffers.transparentPrimitives.size() != inventory_.meshResourceCount())
        throw std::logic_error("Snapshot transparent mesh mapping incomplete");
    for (std::size_t key = 0; key < inventory_.meshResourceCount(); ++key) {
        const auto& mesh = inventory_.meshes.at(key);
        for (const auto index : frozenInstances->buffers.transparentPrimitives[key])
            if (index >= mesh.primitives.size()) throw std::out_of_range("Snapshot transparent primitive mapping");
    }
    board.publish(characterGeometry,
                  CharacterGeometryBindings{frozenContext, frozenInstances, std::move(vertexInputs),
                                            std::move(indexInputs), jointResource, instanceResource,
                                            morphTargetResource, morphWeightResource, skinnedResource});
    board.publish(meshIndirectDraws, declareCulling(graph, context, *frozenInstances));
    board.publish(sceneGeometryView, SceneGeometryView{view_.state.pickables});
}

std::optional<CharacterResource> SkinningAndCullingFeature::declareCulling(RenderGraph& graph,
                                                                           const RenderContext& context,
                                                                           const SceneInstanceSnapshot& snapshot) {
    auto* culling = skin_.gpuCullingFrames[context.currentFrame].get();
    if (!culling || (snapshot.singlePassOpaqueActive && !skin_.visibilityPrototype)) return std::nullopt;
    const auto bounds = mesh::importHostStorage(graph, "cull-bounds", culling->bounds());
    const auto source = mesh::importHostStorage(graph, "cull-source", culling->source());
    rhi::BufferBarrierDesc outputInitial{};
    outputInitial.buffer = culling->output().buffer;
    outputInitial.size = culling->output().size;
    outputInitial.dstStageMask = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    outputInitial.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    const auto indirectResource = graph.importBuffer("cull-output", outputInitial);
    GpuCullParameters parameters{};
    parameters.cullingEnabled = skin_.cullingEnabled ? 1U : 0U;
    if (skin_.cullingEnabled) {
        parameters.planes = skin_.viewFrustum.planes;
        parameters.conservativeMargin = skin_.viewFrustum.conservativeMargin;
        parameters.referenceWPlane = skin_.viewFrustum.referenceWPlane;
    }
    const auto cull = graph.addCommandPass(
        "character-gpu-culling",
        [culling, parameters](rhi::ICommandRecorder& commands) { culling->record(commands, parameters); }, true);
    graph.use(cull, bounds, RenderGraphUsage::Storage, false);
    graph.use(cull, source, RenderGraphUsage::Storage, false);
    graph.use(cull, indirectResource, RenderGraphUsage::Storage, true);
    if (skin_.visibilityPrototype) {
        const auto identities =
            mesh::importHostStorage(graph, "visibility-surface-source", culling->surfaceSource());
        rhi::BufferBarrierDesc initial{};
        initial.buffer = culling->surfaceOutput().buffer;
        initial.size = culling->surfaceOutput().size;
        initial.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        initial.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        const auto output = graph.importBuffer("visibility-surface-output", initial);
        graph.use(cull, identities, RenderGraphUsage::Storage, false);
        graph.use(cull, output, RenderGraphUsage::Storage, true);
    }

    return indirectResource;
}

MeshDepthCommands SkinningAndCullingFeature::declareHierarchy(RenderGraph& graph,
                                                              const SceneGraphResources& resources,
                                                              const CharacterGeometryBindings& geometry,
                                                              const rhi::RenderPassBeginDesc& pass,
                                                              std::function<void(rhi::ICommandRecorder&)> draw) {
    const auto& context = *geometry.context;
    MeshDepthCommands bindings;
    const auto recording = skin_.occlusion.bind(context.currentFrame);
    const auto prepare =
        graph.addGraphicsPass("character-main-depth", skin_.occlusion.depthPass(pass), std::move(draw));
    graph.attachment(prepare, resources.color, RenderGraphUsage::ColorAttachment,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    graph.attachment(prepare, resources.normal, RenderGraphUsage::ColorAttachment,
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (context.displayMaskEnabled)
        graph.attachment(prepare, resources.displayMask, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    graph.attachment(prepare, resources.depth, RenderGraphUsage::DepthAttachment,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);

    geometry.use(graph, prepare, true);
    const auto hierarchy = graph.addResource("character-conservative-hierarchy");
    const auto reduce =
        graph.addCommandPass("character-depth-hierarchy",
                             [owner = &skin_.occlusion, recording, view = context.sceneDepthView](
                                 rhi::ICommandRecorder& commands) { owner->hierarchy(commands, recording, view); });
    graph.use(reduce, resources.depth, RenderGraphUsage::ComputeSampled, false);
    graph.write(reduce, hierarchy);
    const auto input =
        mesh::importHostStorage(graph, "character-occlusion-source", skin_.occlusion.source(recording));
    const auto& output = *skin_.occlusion.output(recording.slot).buffer;
    rhi::BufferBarrierDesc result{};
    result.buffer = output.buffer;
    result.size = output.size;
    result.dstStageMask = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    result.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    bindings.indirect = graph.importBuffer("character-occlusion-output", result);
    const auto cull = graph.addCommandPass("character-occlusion",
                                           [owner = &skin_.occlusion, recording](rhi::ICommandRecorder& commands) {
                                               owner->cull(commands, recording);
                                           });
    graph.read(cull, hierarchy);
    graph.use(cull, input, RenderGraphUsage::Storage, false);
    graph.use(cull, *bindings.indirect, RenderGraphUsage::Storage, true);
    // The split owner publishes sampling-to-depth-loading and color WAW.
    // Logical reads order this explicit transition before the color pass.
    const auto resume = graph.addCommandPass("character-main-depth-resume",
                                             [owner = &skin_.occlusion, recording, depth = context.sceneDepthImage,
                                              colors = context.sceneColorImages](rhi::ICommandRecorder& commands) {
                                                 owner->resume(commands, recording, depth, colors);
                                             });
    graph.read(resume, hierarchy);
    graph.read(resume, *bindings.indirect);
    graph.read(resume, resources.depth);
    bindings.ready = graph.addResource("character-main-depth-ready");
    graph.write(resume, *bindings.ready);

    return bindings;
}

} // namespace azurerender
