#include "scenes/CharacterSceneRenderer.hpp"
#include "render/UniversalFrameData.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/OutlineMaskLayout.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/RenderMath.hpp"
#include "render/SceneGeometryView.hpp"
#include "scenes/CharacterRecordingTransform.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
using namespace internal;

namespace {
struct CharacterSceneBuffers {
    CharacterResource lights, clusterHeaders, clusterIndices;
    std::optional<CharacterResource> transparentIndices;
    std::optional<CharacterResource> irradiance;
};
constexpr RenderGraphKey<CharacterSceneBuffers> sceneBuffers{"character.scene-buffers"};

CharacterResource importHostStorage(RenderGraph& graph, const std::string& name, const rhi::GpuBuffer& buffer) {
    rhi::BufferBarrierDesc initial{};
    initial.buffer = buffer.buffer;
    initial.size = buffer.size;
    initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
    initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    return graph.importBuffer(name, initial);
}
} // namespace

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

void CharacterSceneRenderer::registerPasses(RenderGraph& graph, const SceneGraphResources& resources,
                                            const RenderContext& context) {
    RenderGraphBlackboard board;
    registerViewPasses(graph, resources, context, board);
}

void CharacterSceneRenderer::registerViewPasses(RenderGraph& graph, const SceneGraphResources& resources,
                                                const RenderContext& context, RenderGraphBlackboard& board) {
    for (auto stage :
         {RenderFeatureStage::ComputePrepass, RenderFeatureStage::Shadow, RenderFeatureStage::OpaqueScene})
        registerStagePasses(stage, graph, resources, context, board);
}

void CharacterSceneRenderer::registerStagePasses(RenderFeatureStage stage, RenderGraph& graph,
                                                 const SceneGraphResources& resources,
                                                 const RenderContext& context, RenderGraphBlackboard& board) {
    switch (stage) {
    case RenderFeatureStage::ComputePrepass:
        declareGeometryInputs(graph, resources, context, board);
        board.publish(sceneGeometryView, SceneGeometryView{view_.state.pickables});
        break;
    case RenderFeatureStage::Shadow:
        surface_.staticOpaqueDeclared = false;
        board.publish(reuseShadowDepth,
                      prepareStaticDraws(context, graph.resources().at(resources.shadow).previousDepthSubmission));
        shadowFeature_.declarePasses(graph, resources, context, board);
        break;
    case RenderFeatureStage::OpaqueScene:
        declareOpaquePasses(graph, resources, context, board);
        break;
    default:
        break;
    }
}

void CharacterSceneRenderer::declareGeometryInputs(RenderGraph& graph, const SceneGraphResources& resources,
                                                   const RenderContext& context, RenderGraphBlackboard& board) {
    auto commandContext = context;
    commandContext.scene = {};
    const auto frozenContext = std::make_shared<const RenderContext>(std::move(commandContext));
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
    const auto lightResource = importHostStorage(graph, "character-lights", lighting_.lightBuffers[context.currentFrame]);
    const auto morphTargetResource = importHostStorage(graph, "character-morph-targets-v1", skin_.morphTargetBuffer);
    const auto morphWeightResource =
        importHostStorage(graph, "character-morph-weights", skin_.morphWeightBuffers[context.currentFrame]);
    const auto instanceResource =
        importHostStorage(graph, "character-instances-v2", skin_.instanceBuffers[context.currentFrame]);
    if (lighting_.fog)
        lighting_.fog->declarePasses(graph, resources, context, board);
    else
        board.publish(characterFog, CharacterFogOutputs{});
    const auto clusterHeaderResource =
        importHostStorage(graph, "character-cluster-headers", lighting_.clusterHeaderBuffers[context.currentFrame]);
    const auto clusterIndexResource =
        importHostStorage(graph, "character-cluster-indices", lighting_.clusterIndexBuffers[context.currentFrame]);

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
        const auto pass = graph.addCommandPass(
            "character-transparent-prepare",
            [owner, ticket](rhi::ICommandRecorder& commands) { owner->record(commands, *ticket); });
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
    std::optional<RenderGraph::PassId> skinningPass;
    if (bindings_.computeSkinningEnabled) {
        skinningPass = graph.addCommandPass(
            "character-skinning",
            [this, frozenContext, dispatches = skin_.dispatches, ticket = skin_.outputTicket,
             meshCount = inventory_.meshResourceCount()](rhi::ICommandRecorder& commands) {
                for (std::uint32_t meshKey = 0; meshKey < meshCount; ++meshKey)
                    recordComputeSkinningMesh(*frozenContext, meshKey, &commands, &dispatches);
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
            if (index >= mesh.primitives.size())
                throw std::out_of_range("Snapshot transparent primitive mapping");
    }
    board.publish(characterGeometry,
                  CharacterGeometryBindings{frozenContext, frozenInstances, std::move(vertexInputs),
                                            std::move(indexInputs), jointResource, instanceResource,
                                            morphTargetResource, morphWeightResource, skinnedResource});
    std::optional<CharacterResource> grid;
    if (!lighting_.grids.empty())
        grid = importHostStorage(graph, "character-irradiance-grid",
                                 lighting_.grids.at(context.currentFrame));
    board.publish(sceneBuffers, CharacterSceneBuffers{lightResource, clusterHeaderResource, clusterIndexResource,
                                                      gpuTransparentResource, grid});
}

std::optional<CharacterResource> CharacterSceneRenderer::declareCulling(RenderGraph& graph,
                                                                        const RenderContext& context,
                                                                        const SceneInstanceSnapshot& snapshot) {
    auto* culling = skin_.gpuCullingFrames[context.currentFrame].get();
    if (!culling || (snapshot.singlePassOpaqueActive && !skin_.visibilityPrototype)) return std::nullopt;
    const auto bounds = importHostStorage(graph, "cull-bounds", culling->bounds());
    const auto source = importHostStorage(graph, "cull-source", culling->source());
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
        const auto identities = importHostStorage(graph, "visibility-surface-source", culling->surfaceSource());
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

struct CharacterSceneRenderer::ReferenceVisibility {
    CharacterResource materialIds;
    RenderGraph::PassId producer;

    void use(RenderGraph& graph, RenderGraph::PassId pass) const {
        // The visibility owner transitions its RG8 output inside the command pass.
        graph.dependsOn(pass, producer);
        graph.use(pass, materialIds, RenderGraphUsage::Sampled, false);
    }
};

std::optional<CharacterSceneRenderer::ReferenceVisibility>
CharacterSceneRenderer::declareReferenceDepth(RenderGraph& graph, const CharacterGeometryBindings& geometry,
                                              std::optional<CharacterResource> objectAtlasResource) {
    const auto demand = SceneReferenceDepthPass::active(surface_.referenceCamera);
    if (!demand.depth) return {};
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto slot = frozenContext->currentFrame;
    std::optional<ReferenceVisibility> visibility;
    const auto pass = graph.addGraphicsPass(
        "character-reference-depth", surface_.referencePass.targets().begin(slot),
        [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
            recordDepthCoverage(*frozenContext, *frozenInstances, commands, DepthCoverageMode::ReferenceDepth);
        });
    rhi::ImageBarrierDesc raster{};
    raster.image = surface_.referencePass.targets().rasterImage(slot);
    rhi::ImageBarrierDesc hardware{};
    hardware.image = surface_.referencePass.targets().hardwareImage(slot);
    hardware.aspectMask = surface_.referencePass.targets().hardwareAspects();
    const auto rasterResource = graph.importImage("character-reference-r32", raster);
    graph.attachment(pass, rasterResource, RenderGraphUsage::ColorAttachment,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    graph.attachment(pass, graph.importImage("character-reference-d32", hardware),
                     RenderGraphUsage::DepthAttachment, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    if (surface_.referencePass.targets().visibilityInputs()) {
        rhi::ImageBarrierDesc normal{};
        normal.image = surface_.referencePass.targets().packedNormalImage(slot);
        rhi::ImageBarrierDesc identity{};
        identity.image = surface_.referencePass.targets().objectIdImage(slot);
        const auto normalResource = graph.importImage("character-reference-normal", normal);
        const auto identityResource = graph.importImage("character-reference-object-id", identity);
        graph.attachment(pass, normalResource, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        graph.attachment(pass, identityResource, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (demand.objects) {

            const auto output =
                graph.addCommandPass("character-reference-object-visibility",
                                     [this, slot, frozenInstances](rhi::ICommandRecorder& commands) {
                                         surface_.referencePass.recordObjects(
                                             commands, slot, *frozenInstances, *surface_.referenceCamera,
                                             shadows_.objectAtlas ? shadows_.objectAtlas->view() : VK_NULL_HANDLE);
                                     });
            if (shadows_.objectShadowPrepared) visibility = ReferenceVisibility{identityResource, output};
            if (objectAtlasResource) {
                for (const auto input : {rasterResource, normalResource, identityResource, *objectAtlasResource})
                    graph.use(output, input, RenderGraphUsage::Sampled, false);
            } else
                graph.dependsOn(output, pass);
        }
    }

    geometry.use(graph, pass, true);
    surface_.referencePass.stage(slot, demand.visibility, demand.objects);
    return visibility;
}

// A command buffer may be recorded on a worker and later reused. Each recording
// replaces exactly one slot. Execution reads completed slots without mutating them.
struct CharacterSceneRenderer::MainCounters {
    static constexpr std::size_t maxTransparentChunks = 4;
    SceneSubmissionCounters depth{};
    std::array<SceneSubmissionCounters, 1 + maxTransparentChunks> draws{};

    SceneSubmissionCounters* beginChunk(std::size_t chunk) {
        auto& value = draws.at(chunk);
        value = {};
        return &value;
    }

    void publish(SceneSubmissionCounters& output, const SceneInstanceSnapshot& snapshot) const {
        output.instances += snapshot.instances.size();
        output.visibleInstances += snapshot.visibleIndices.size();
        const auto add = [&](const SceneSubmissionCounters& part) {
            output.drawCalls += part.drawCalls;
            output.indirectDrawCalls += part.indirectDrawCalls;
            output.descriptorSetBinds += part.descriptorSetBinds;
            output.pipelineBinds += part.pipelineBinds;
            output.pushConstantUpdates += part.pushConstantUpdates;
        };
        add(depth);
        for (const auto& chunk : draws) add(chunk);
    }
};

struct CharacterSceneRenderer::DepthCommands {
    std::optional<CharacterResource> indirect, ready, radianceSelected;
    void use(RenderGraph& graph, RenderGraph::PassId main) const {
        if (indirect) graph.use(main, *indirect, RenderGraphUsage::IndirectBuffer, false);
        if (ready) graph.read(main, *ready);
        if (radianceSelected) graph.use(main, *radianceSelected, RenderGraphUsage::IndirectBuffer, false);
    }
};

CharacterSceneRenderer::DepthCommands CharacterSceneRenderer::declareDepthCommands(
    RenderGraph& graph, const SceneGraphResources& resources, const CharacterGeometryBindings& geometry,
    CharacterResource radiance, const std::shared_ptr<MainCounters>& mainCounters) {
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto& context = *frozenContext;
    if (!mainDepthSplitActive(context)) return {};
    DepthCommands bindings;
    const auto recording = skin_.occlusion.bind(context.currentFrame);
    const auto prepare = graph.addGraphicsPass(
        "character-main-depth", skin_.occlusion.depthPass(mainPassDescription(context)),
        [this, frozenContext, frozenInstances, mainCounters](rhi::ICommandRecorder& commands) {
            if (mainCounters) mainCounters->depth = {};
            recordDepthCoverage(*frozenContext, *frozenInstances, commands, DepthCoverageMode::MainPrefill,
                                mainCounters ? &mainCounters->depth : nullptr);
        });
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
    const auto reduce = graph.addCommandPass(
        "character-depth-hierarchy",
        [owner = &skin_.occlusion, recording, view = context.sceneDepthView](rhi::ICommandRecorder& commands) {
            owner->hierarchy(commands, recording, view);
        });
    graph.use(reduce, resources.depth, RenderGraphUsage::ComputeSampled, false);
    graph.write(reduce, hierarchy);
    const auto input = importHostStorage(graph, "character-occlusion-source", skin_.occlusion.source(recording));
    const auto& output = *skin_.occlusion.output(recording.slot).buffer;
    rhi::BufferBarrierDesc result{};
    result.buffer = output.buffer;
    result.size = output.size;
    result.dstStageMask = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    result.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    bindings.indirect = graph.importBuffer("character-occlusion-output", result);
    const auto cull = graph.addCommandPass(
        "character-occlusion",
        [owner = &skin_.occlusion, recording](rhi::ICommandRecorder& commands) { owner->cull(commands, recording); });
    graph.read(cull, hierarchy);
    graph.use(cull, input, RenderGraphUsage::Storage, false);
    graph.use(cull, *bindings.indirect, RenderGraphUsage::Storage, true);
    // The split owner publishes sampling-to-depth-loading and color WAW.
    // Logical reads order this explicit transition before the color pass.
    const auto resume = graph.addCommandPass(
        "character-main-depth-resume",
        [owner = &skin_.occlusion, recording, depth = context.sceneDepthImage, colors = context.sceneColorImages](
            rhi::ICommandRecorder& commands) { owner->resume(commands, recording, depth, colors); });
    graph.read(resume, hierarchy);
    graph.read(resume, *bindings.indirect);
    graph.read(resume, resources.depth);
    bindings.ready = graph.addResource("character-main-depth-ready");
    graph.write(resume, *bindings.ready);

    if (!surface_.radianceSelection.active(context.currentFrame, true)) return bindings;
    const auto selection =
        surface_.radianceSelection.bind(context.currentFrame, context.sceneDepthImage, context.sceneDepthView,
                                bindings_.graphics.view().layout, bindings_.sampling.copyPipeline(), bindings_.sampling.commitPipeline(),
                                bindings_.descriptors.sets(), bindings_.bindlessTextures ? 1 : totalMaterialCount());
    const auto& predicate = surface_.surfaceRadiance->selectionBuffer(static_cast<unsigned>(context.currentFrame));
    const auto flag = importHostStorage(graph, "character-radiance-predicate", predicate);
    rhi::ImageBarrierDesc depthInitial{};
    depthInitial.image = surface_.radianceSelection.validationDepth(context.currentFrame);
    depthInitial.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    const auto depthReplay = graph.importImage("character-radiance-depth-replay", depthInitial);
    const auto copy =
        graph.addCommandPass("character-radiance-depth-copy",
                             [owner = &surface_.radianceSelection, selection](rhi::ICommandRecorder& commands) {
                                 owner->recordDepthCopy(commands, selection);
                             });
    graph.read(copy, *bindings.ready);
    graph.read(copy, resources.depth);
    graph.attachment(copy, depthReplay, RenderGraphUsage::DepthAttachment,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    graph.use(copy, flag, RenderGraphUsage::FragmentStorage, true);
    const auto validate = graph.addGraphicsPass(
        "character-radiance-validation", surface_.radianceSelection.validationDescription(selection),
        [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
            recordDepthCoverage(*frozenContext, *frozenInstances, commands,
                                DepthCoverageMode::RadianceValidation);
        });
    graph.read(validate, *bindings.ready);
    graph.use(validate, *bindings.indirect, RenderGraphUsage::IndirectBuffer, false);
    graph.attachment(validate, depthReplay, RenderGraphUsage::DepthAttachment,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    graph.use(validate, flag, RenderGraphUsage::FragmentStorage, true);
    graph.use(validate, radiance, RenderGraphUsage::Sampled, false);

    geometry.use(graph, validate, true);
    const auto& selectionOutput = *surface_.radianceSelection.indirect(context.currentFrame);
    rhi::BufferBarrierDesc initial{};
    initial.buffer = selectionOutput.buffer;
    initial.size = selectionOutput.size;
    initial.dstStageMask = VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    initial.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    bindings.radianceSelected = graph.importBuffer("character-radiance-selected-commands", initial);
    const auto choose =
        graph.addCommandPass("character-radiance-selection",
                             [owner = &surface_.radianceSelection, selection](rhi::ICommandRecorder& commands) {
                                 owner->record(commands, selection);
                             });
    graph.use(choose, flag, RenderGraphUsage::Storage, true);
    graph.use(choose, *bindings.indirect, RenderGraphUsage::Storage, false);
    graph.use(choose, *bindings.radianceSelected, RenderGraphUsage::Storage, true);

    return bindings;
}

RenderGraph::PassId
CharacterSceneRenderer::declareMaterialDraws(RenderGraph& graph, const SceneGraphResources& resources,
                                             const CharacterGeometryBindings& geometry,
                                             const std::shared_ptr<MainCounters>& mainCounters) {
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto& context = *frozenContext;
    const auto materialDraws = [this, frozenContext, mainCounters,
                                frozenInstances](rhi::ICommandRecorder& commands) {
        if (mainCounters) mainCounters->draws = {};
        recordMainDraws(*frozenContext, MainStage::All, frozenInstances.get(), 0, static_cast<std::size_t>(-1),
                        &commands, mainCounters ? &mainCounters->draws.front() : nullptr);
    };
    const auto afterMaterials = [this, frozenContext, frozenInstances,
                                 mainCounters](rhi::ICommandRecorder& commands) {
        if (mainCounters) mainCounters->publish(*frozenContext->submissionCounters, *frozenInstances);
        finishMaterialDraws(*frozenContext, commands);
    };

    if (outline_.localPass) return declareLocalLighting(graph, resources, context, materialDraws, afterMaterials);
    const auto main =
        graph.addGraphicsPass("character-main", mainPassDescription(context), materialDraws, afterMaterials);
    // Ordered stencil draws must surround transparency in the same command buffer.
    if (!bindings_.graphics.view().surfaces.ordered.empty()) return main;

    const auto count = frozenInstances->visibleIndices.size();
    const auto transparentChunks =
        surface_.transparentDrawsPrepared
            ? std::clamp<std::size_t>((count + 7) / 8, 1, MainCounters::maxTransparentChunks)
            : 0;
    std::vector<std::function<void(rhi::ICommandRecorder&)>> mainChunks;
    mainChunks.reserve(1 + transparentChunks);
    for (std::size_t chunk = 0; chunk <= transparentChunks; ++chunk) {
        const auto first = chunk == 0 ? 0 : count * (chunk - 1) / transparentChunks;
        const auto end = chunk == 0 ? 0 : count * chunk / transparentChunks;
        mainChunks.push_back([this, frozenContext, mainCounters, chunk, first, end,
                              frozenInstances](rhi::ICommandRecorder& commands) {
            recordMainDraws(*frozenContext, chunk == 0 ? MainStage::Opaque : MainStage::Transparent,
                            frozenInstances.get(), first, end - first, &commands,
                            mainCounters ? mainCounters->beginChunk(chunk) : nullptr);
        });
    }
    graph.setRecordingChunks(main, std::move(mainChunks));
    return main;
}

std::shared_ptr<const PlanarReflectionGpu::Draws>
CharacterSceneRenderer::freezeReflectionDraws(std::size_t slot) const {
    auto draws = std::make_shared<PlanarReflectionGpu::Draws>();
    if (!reflection_.planarView) return draws;
    if (!skin_.snapshot) throw std::logic_error("Expected the submitted scene snapshot");
    PlanarReflectionGpu::Inputs inputs{*inventory_.gpu, inventory_.materials, bindings_.descriptors,
                                      skin_.snapshot->nodeWorldOpacities, slot};
    bool active = false;
    // The main eye's visible subset omits objects reflected from off screen.
    const auto& instances = skin_.snapshot->instances;
    for (std::size_t i = 0; i < instances.size(); ++i) {
        const auto& instance = instances[i];
        inputs.instance = static_cast<std::uint32_t>(i);
        const auto& bounds = instance.worldBounds;
        if (!reflection_.planarView->accepts(bounds.minimum, bounds.maximum)) continue;
        const auto key = instance.meshKey;
        const auto& mesh = inventory_.meshes.at(key);
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        inputs.radiance = reflection_.planarSources.includes(instance.nodeId);
        const auto before = draws->size();
        reflection_.planar->append(*draws, inputs, mesh, key, instance.model, pose.jointBase, pose.morph);
        active |= inputs.radiance && draws->size() > before;
    }
    if (!active) draws->clear();
    return draws;
}

void CharacterSceneRenderer::declareOpaquePasses(RenderGraph& graph, const SceneGraphResources& resources,
                                                 const RenderContext& context, RenderGraphBlackboard& board) {
    const auto& geometry = board.require(characterGeometry);
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto& [lightResource, clusterHeaderResource, clusterIndexResource, gpuTransparentResource, grid] =
        board.require(sceneBuffers);
    const auto& [fogResource, generatedFog] = board.require(characterFog);
    const auto& [boundsResource, objectRecordsResource, objectAtlasResource, shadowReady] =
        board.require(characterShadow);

    const auto mainCounters = context.submissionCounters ? std::make_shared<MainCounters>() : nullptr;
    const auto indirectResource = declareCulling(graph, context, *frozenInstances);
    const auto visibility = declareReferenceDepth(graph, geometry, objectAtlasResource);
    std::optional<RenderGraph::ResourceId> mirror;
    if (reflection_.planar) {
        const auto slot = context.currentFrame;
        const auto draws = freezeReflectionDraws(slot);
        const auto pass = graph.addGraphicsPass("character-planar-view", reflection_.planar->begin(slot),
            [owner = reflection_.planar.get(), draws](rhi::ICommandRecorder& cmd) { owner->record(cmd, *draws); });
        mirror = graph.addResource("character-planar-radiance");
        graph.write(pass, *mirror);
        geometry.use(graph, pass, false);
        if (grid) graph.use(pass, *grid, RenderGraphUsage::FragmentStorage, false);
    }
    const auto useMaterialInputs = [&](RenderGraph::PassId pass) {
        if (mirror) graph.read(pass, *mirror);
        if (visibility) visibility->use(graph, pass);
        geometry.use(graph, pass, true);
        graph.use(pass, resources.shadow, RenderGraphUsage::Sampled, false);
        if (boundsResource)
            graph.use(pass, *boundsResource, RenderGraphUsage::FragmentStorage, false);
        else
            graph.dependsOn(pass, shadowReady);
        if (objectRecordsResource)
            graph.use(pass, *objectRecordsResource, RenderGraphUsage::FragmentStorage, false);
        if (objectAtlasResource) graph.use(pass, *objectAtlasResource, RenderGraphUsage::Sampled, false);
        graph.use(pass, lightResource, RenderGraphUsage::FragmentStorage, false);
        if (grid) graph.use(pass, *grid, RenderGraphUsage::FragmentStorage, false);
        graph.use(pass, clusterHeaderResource, RenderGraphUsage::FragmentStorage, false);
        graph.use(pass, clusterIndexResource, RenderGraphUsage::FragmentStorage, false);
    };

    const bool cachedOpaque = surface_.staticDraws.opaqueReady();
    const auto preserve = [cachedOpaque](rhi::ImageBarrierDesc& state) {
        if (!cachedOpaque) return;
        const bool depth = (state.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
        state.newLayout =
            depth ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        state.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    };
    rhi::ImageBarrierDesc overlayInitial{};
    overlayInitial.image = surface_.overlaySceneDepth[context.currentFrame].image.image;
    overlayInitial.newLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    preserve(overlayInitial);
    const auto overlayDepth = graph.importImage("character-overlay-depth", overlayInitial);
    rhi::RenderPassBeginDesc overlayBegin{};
    overlayBegin.renderPass = snapshotPass();
    overlayBegin.framebuffer = snapshotFramebuffer(context.currentFrame);
    overlayBegin.extent = context.renderExtent;
    VkClearValue linearClear{};
    linearClear.color.float32[0] = 100000;
    VkClearValue depthClear{};
    depthClear.depthStencil = {1, 0};
    VkClearValue colorClear{};
    overlayBegin.clearValues = surface_.snapshotMultisampling
                                   ? std::vector<VkClearValue>{colorClear, depthClear, linearClear}
                                   : std::vector<VkClearValue>{colorClear, linearClear, depthClear};
    std::array<RenderGraph::ResourceId, 3> snapshotSources{};
    if (surface_.snapshotMultisampling) {
        std::optional<std::array<RenderGraph::ResourceId, 2>> primary;
        if (surface_.snapshotMultisampling->reusesPrimaryAttachments())
            primary = std::array<RenderGraph::ResourceId, 2>{resources.color, resources.depth};
        snapshotSources = surface_.snapshotMultisampling->importSources(
            graph, context.currentFrame, "character-opaque-source", primary);
    }
    if (surface_.surfaceRadiance)
        for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
            overlayBegin.clearValues.push_back(SurfaceRadianceCache::clearValue(kind));
    else if (surface_.singlePassOpaquePrepared)
        for (unsigned kind = 0; kind < 3; ++kind) overlayBegin.clearValues.push_back(VkClearValue{});
    rhi::ImageBarrierDesc snapshotState{};
    snapshotState.image = surface_.opaqueColor[context.currentFrame].image.image;
    preserve(snapshotState);
    const auto snapshotColor = graph.importImage(kCameraOpaqueColorResource, snapshotState,
                                                 surface_.opaqueColor[context.currentFrame].view);
    board.publish(universal::opaqueColor, snapshotColor);
    rhi::ImageBarrierDesc depthState{};
    depthState.image = surface_.overlayDepthAttachments[context.currentFrame].image;
    depthState.aspectMask = depthBarrierAspects(context.depthFormat);
    preserve(depthState);
    const auto snapshotDepth = graph.importImage("character-opaque-hardware-depth", depthState);
    std::array<std::optional<RenderGraph::ResourceId>, 3> singlePassResources{};
    if (surface_.singlePassOpaquePrepared) {
        rhi::ImageBarrierDesc normalState{};
        normalState.image = surface_.singlePassNormal[context.currentFrame].image.image;
        preserve(normalState);
        singlePassResources[0] = graph.importImage("character-single-pass-normal", normalState);
        rhi::ImageBarrierDesc responseState{};
        responseState.image = surface_.singlePassSsrResponse[context.currentFrame].image.image;
        preserve(responseState);
        singlePassResources[1] = graph.importImage("character-single-pass-ssr-response", responseState);
        rhi::ImageBarrierDesc ambientState{};
        ambientState.image = surface_.singlePassSsrAmbient[context.currentFrame].image.image;
        preserve(ambientState);
        singlePassResources[2] = graph.importImage("character-single-pass-ssr-ambient", ambientState);
    }
    std::optional<RenderGraph::ResourceId> opaqueStorage;
    if (surface_.opaqueRadianceActive) {
        const auto slot = static_cast<unsigned>(context.currentFrame);
        const auto& buffer = surface_.opaqueRadiance->buffer(slot);
        rhi::BufferBarrierDesc state{};
        state.buffer = buffer.buffer;
        state.size = buffer.size;
        state.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        opaqueStorage = graph.importBuffer("character-opaque-radiance", state);
        const auto clear = graph.addCommandPass(
            "character-opaque-radiance-clear",
            [this, slot](rhi::ICommandRecorder& commands) { surface_.opaqueRadiance->recordClear(commands, slot); });
        graph.use(clear, *opaqueStorage, RenderGraphUsage::Storage, true);
    }
    std::optional<RenderGraph::ResourceId> radianceStatisticsResource;
    std::array<RenderGraph::ResourceId, SurfaceRadianceCache::kAttachments> radianceResources{};
    RenderGraph::PassId prepass;
    if (cachedOpaque) {
        // The graphics pass clears its attachments on begin. Publish the
        // preserved images through a read-only graph node instead.
        prepass = graph.addCommandPass("character-opaque-depth", [](rhi::ICommandRecorder&) {});
        for (const auto id : {overlayDepth, snapshotColor, snapshotDepth})
            graph.use(prepass, id, RenderGraphUsage::Sampled, false);
        for (const auto& id : singlePassResources) graph.use(prepass, *id, RenderGraphUsage::Sampled, false);
    } else {
        prepass = graph.addGraphicsPass("character-opaque-depth", overlayBegin,
                                        [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
                                            recordOverlayDepth(*frozenContext, *frozenInstances, commands);
                                        });

        useMaterialInputs(prepass);
        if (opaqueStorage) graph.use(prepass, *opaqueStorage, RenderGraphUsage::FragmentStorage, true);

        if (surface_.snapshotMultisampling) {
            for (unsigned i = 0; i < 3; ++i)
                graph.attachment(prepass, snapshotSources[i],
                                 i == 1 ? RenderGraphUsage::DepthAttachment : RenderGraphUsage::ColorAttachment,
                                 i == 1 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                        : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            surface_.snapshotMultisampling->schedule(graph, context.currentFrame, context.currentFrame, snapshotSources,
                                             {snapshotColor, snapshotDepth, overlayDepth},
                                             "character-opaque-resolve");
        } else {
            graph.attachment(prepass, overlayDepth, RenderGraphUsage::ColorAttachment,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            graph.attachment(prepass, snapshotColor, RenderGraphUsage::ColorAttachment,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            graph.attachment(prepass, snapshotDepth, RenderGraphUsage::DepthAttachment,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
            if (surface_.singlePassOpaquePrepared)
                for (const auto& resource : singlePassResources)
                    graph.attachment(prepass, *resource, RenderGraphUsage::ColorAttachment,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        if (surface_.surfaceRadiance && surface_.surfaceRadiance->statisticsEnabled()) {
            const auto& buffer = surface_.surfaceRadiance->statisticsBuffer(context.currentFrame);
            rhi::BufferBarrierDesc initial{};
            initial.buffer = buffer.buffer;
            initial.size = buffer.size;
            initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
            initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
            radianceStatisticsResource = graph.importBuffer("character-radiance-statistics", initial);
            graph.use(prepass, *radianceStatisticsResource, RenderGraphUsage::FragmentStorage, true);
        }
        if (surface_.surfaceRadiance)
            for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind) {
                rhi::ImageBarrierDesc initial;
                initial.image = surface_.surfaceRadiance->texture(context.currentFrame, kind).image.image;
                radianceResources[kind] =
                    graph.importImage("character-surface-radiance-" + std::to_string(kind), initial);
                graph.attachment(prepass, radianceResources[kind], RenderGraphUsage::ColorAttachment,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
    }
    surface_.staticOpaqueDeclared = true;
    outlineFeature_.declarePasses(graph, resources, context, board);
    const auto& outlineMaskResource = board.require(characterOutline);
    board.publish(characterReflectionInputs,
                  CharacterReflectionInputs{snapshotDepth, overlayDepth, snapshotColor, gpuTransparentResource});
    reflectionFeature_.declarePasses(graph, resources, context, board);
    const auto& reflectionResource = board.require(characterReflection);

    const auto commands = declareDepthCommands(graph, resources, geometry, radianceResources[3], mainCounters);
    const auto main = declareMaterialDraws(graph, resources, geometry, mainCounters);
    useMaterialInputs(main);
    commands.use(graph, main);
    if (cachedOpaque) graph.dependsOn(main, prepass);
    graph.use(main, overlayDepth, RenderGraphUsage::Sampled, false);
    graph.use(main, snapshotColor, RenderGraphUsage::Sampled, false);
    if (frozenInstances->singlePassOpaqueActive) {
        graph.use(main, snapshotDepth, RenderGraphUsage::Sampled, false);
        for (const auto& resource : singlePassResources)
            graph.use(main, *resource, RenderGraphUsage::Sampled, false);
    }
    if (radianceStatisticsResource)
        graph.use(main, *radianceStatisticsResource, RenderGraphUsage::FragmentStorage, true);
    if (opaqueStorage) graph.use(main, *opaqueStorage, RenderGraphUsage::FragmentStorage, false);
    if (surface_.surfaceRadiance)
        for (auto resource : radianceResources) graph.use(main, resource, RenderGraphUsage::Sampled, false);
    if (reflectionResource) graph.read(main, *reflectionResource);
    if (fogResource) {
        graph.use(main, *fogResource, RenderGraphUsage::FragmentStorage, false);
        if (generatedFog) graph.use(main, *generatedFog, RenderGraphUsage::Sampled, false);
        if (surface_.snapshotMultisampling) graph.use(main, snapshotSources[2], RenderGraphUsage::Sampled, false);
    }
    if (outlineMaskResource) graph.use(main, *outlineMaskResource, RenderGraphUsage::Sampled, false);
    if (gpuTransparentResource) graph.use(main, *gpuTransparentResource, RenderGraphUsage::IndexBuffer, false);
    if (indirectResource) graph.use(main, *indirectResource, RenderGraphUsage::IndirectBuffer, false);
    if (!outline_.localPass) {
        graph.attachment(main, resources.color, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        graph.attachment(main, resources.normal, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    graph.attachment(main, resources.depth, RenderGraphUsage::DepthAttachment,
                     VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    if (context.displayMaskEnabled) {
        if (resources.displayMask == UINT32_MAX)
            throw std::invalid_argument("Display transform requires an imported view mask");
        graph.attachment(main, resources.displayMask, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    if (reflection_.motion.enabled() && context.motionOutput) {
        if (resources.motion == UINT32_MAX || resources.motionSurfaceDepth == UINT32_MAX)
            throw std::invalid_argument("Motion-enabled renderer requires imported view outputs");
        const auto pass = graph.addCommandPass(
            "character-motion", [this, frozenContext, draws = reflection_.motion.draws()](rhi::ICommandRecorder& commands) {
                reflection_.motion.encoder().record(commands, frozenContext->currentFrame, frozenContext->imageIndex,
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
