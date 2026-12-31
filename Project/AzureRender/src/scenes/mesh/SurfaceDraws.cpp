#include "scenes/mesh/OpaqueAndTransparentFeature.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshDrawEncoder.hpp"
#include "scenes/mesh/SkinningAndCullingFeature.hpp"
#include "scenes/mesh/OutlineAndPostFeature.hpp"
#include "render/RecordingWorkerPool.hpp"
#include <algorithm>

namespace azurerender {
// A command buffer may be recorded on a worker and later reused. Each recording
// replaces exactly one slot. Execution reads completed slots without mutating them.
struct OpaqueAndTransparentFeature::MainCounters {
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
        for (const auto& chunk : draws)
            add(chunk);
    }
};

MeshDepthCommands OpaqueAndTransparentFeature::declareDepthCommands(
    RenderGraph& graph, const SceneGraphResources& resources, const CharacterGeometryBindings& geometry,
    CharacterResource radiance, const std::shared_ptr<MainCounters>& mainCounters) {
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto& context = *frozenContext;
    if (!draws_.mainDepthSplitActive(context, frozenInstances->singlePassOpaqueActive)) return {};
    auto bindings = skinningFeature_.declareHierarchy(
        graph, resources, geometry, draws_.mainPassDescription(context, frozenInstances->singlePassOpaqueActive),
        [this, frozenContext, frozenInstances, mainCounters](rhi::ICommandRecorder& commands) {
            if (mainCounters) mainCounters->depth = {};
            draws_.recordDepthCoverage(*frozenContext, *frozenInstances, commands,
                                       MeshDrawEncoder::DepthCoverageMode::MainPrefill,
                                       mainCounters ? &mainCounters->depth : nullptr);
        });
    if (!surface_.radianceSelection.active(context.currentFrame, true)) return bindings;
    const auto selection = surface_.radianceSelection.bind(
        context.currentFrame, context.sceneDepthImage, context.sceneDepthView, bindings_.graphics.view().layout,
        bindings_.sampling.copyPipeline(), bindings_.sampling.commitPipeline(), bindings_.descriptors.sets(),
        bindings_.bindlessTextures ? 1 : inventory_.materials.size(), bindings_.uniforms.sets(context.currentFrame));
    const auto& predicate = surface_.surfaceRadiance->selectionBuffer(static_cast<unsigned>(context.currentFrame));
    const auto flag = mesh::importHostStorage(graph, "character-radiance-predicate", predicate);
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
            draws_.recordDepthCoverage(*frozenContext, *frozenInstances, commands,
                                       MeshDrawEncoder::DepthCoverageMode::RadianceValidation);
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

RenderGraph::PassId OpaqueAndTransparentFeature::declareMaterialDraws(
    RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& declaration,
    const CharacterGeometryBindings& geometry,
    const std::shared_ptr<MainCounters>& mainCounters, std::optional<rhi::BufferBarrierDesc> historyReadback) {
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto& context = *frozenContext;
    const auto materialDraws = [this, frozenContext, mainCounters,
                                frozenInstances](rhi::ICommandRecorder& commands) {
        if (mainCounters) mainCounters->draws = {};
        draws_.recordMainDraws(*frozenContext, MeshDrawEncoder::MainStage::All, *frozenInstances, 0,
                               static_cast<std::size_t>(-1), commands,
                               mainCounters ? &mainCounters->draws.front() : nullptr);
    };
    const auto afterMaterials = [this, frozenContext, frozenInstances, historyReadback,
                                 mainCounters](rhi::ICommandRecorder& commands) {
        if (mainCounters) mainCounters->publish(*frozenContext->submissionCounters, *frozenInstances);
        if (surface_.surfaceRadiance)
            surface_.surfaceRadiance->recordStatisticsReady(commands, frozenContext->currentFrame);
        if (historyReadback) commands.bufferBarrier(*historyReadback);
        if (frozenContext->gpuTimingEnabled)
            commands.writeTimestamp(frozenContext->timestampQueryPool, 2, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    };

    if (outline_.localPass)
        return outlineFeature_.declareLocalLighting(
            graph, resources, declaration,
            draws_.mainPassDescription(context, frozenInstances->singlePassOpaqueActive).clearValues, materialDraws,
            afterMaterials);
    const auto main = graph.addGraphicsPass(
        "character-main", draws_.mainPassDescription(context, frozenInstances->singlePassOpaqueActive),
        materialDraws, afterMaterials);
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
            draws_.recordMainDraws(*frozenContext,
                                   chunk == 0 ? MeshDrawEncoder::MainStage::Opaque
                                              : MeshDrawEncoder::MainStage::Transparent,
                                   *frozenInstances, first, end - first, commands,
                                   mainCounters ? mainCounters->beginChunk(chunk) : nullptr);
        });
    }
    graph.setRecordingChunks(main, std::move(mainChunks));
    return main;
}

void OpaqueAndTransparentFeature::declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                                                const RenderContext& context, RenderGraphBlackboard& board) {
    const auto& geometry = board.require(characterGeometry);
    const auto& [snapshotDepth, overlayDepth, snapshotColor, gpuTransparentResource] =
        board.require(characterReflectionInputs);
    const auto& [fogResource, generatedFog] = board.require(characterFog);
    const auto& snapshot = board.require(meshSurfaceSnapshot);
    const auto outlineMaskResource = mesh::optionalResource(board, characterOutline);
    const auto reflectionResource = mesh::optionalResource(board, characterReflection);
    const auto indirectResource = board.require(meshIndirectDraws);
    const auto* shadow = board.find(characterShadow);
    const auto mainCounters = context.submissionCounters ? std::make_shared<MainCounters>() : nullptr;
    const auto commands = declareDepthCommands(graph, resources, geometry, snapshot.radiance[3], mainCounters);
    const auto main = declareMaterialDraws(graph, resources, context, geometry, mainCounters,
                                           shadow ? shadow->historyReadback : std::nullopt);
    declareSurfaceReads(graph, main, resources, board, snapshot.visibility);
    commands.use(graph, main);
    if (snapshot.preserved) graph.dependsOn(main, *snapshot.preserved);
    graph.use(main, overlayDepth, RenderGraphUsage::Sampled, false);
    graph.use(main, snapshotColor, RenderGraphUsage::Sampled, false);
    if (geometry.instances->singlePassOpaqueActive) {
        graph.use(main, snapshotDepth, RenderGraphUsage::Sampled, false);
        for (const auto& resource : snapshot.singlePass)
            graph.use(main, *resource, RenderGraphUsage::Sampled, false);
    }
    if (snapshot.statistics) graph.use(main, *snapshot.statistics, RenderGraphUsage::FragmentStorage, true);
    if (snapshot.storage) graph.use(main, *snapshot.storage, RenderGraphUsage::FragmentStorage, false);
    if (surface_.surfaceRadiance)
        for (auto resource : snapshot.radiance)
            graph.use(main, resource, RenderGraphUsage::Sampled, false);
    if (reflectionResource) graph.read(main, *reflectionResource);
    if (fogResource) {
        graph.use(main, *fogResource, RenderGraphUsage::FragmentStorage, false);
        if (generatedFog) graph.use(main, *generatedFog, RenderGraphUsage::Sampled, false);
        if (surface_.snapshotMultisampling) graph.use(main, snapshot.sources[2], RenderGraphUsage::Sampled, false);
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
}
} // namespace azurerender
