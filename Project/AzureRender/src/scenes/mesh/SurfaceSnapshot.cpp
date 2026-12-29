#include "scenes/mesh/OpaqueAndTransparentFeature.hpp"
#include "scenes/mesh/MeshDrawEncoder.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/UniversalFrameData.hpp"

namespace azurerender {
std::optional<ReferenceVisibility>
OpaqueAndTransparentFeature::declareReferenceDepth(RenderGraph& graph, const CharacterGeometryBindings& geometry,
                                                   std::optional<CharacterResource> objectAtlasResource) {
    const auto demand = SceneReferenceDepthPass::active(surface_.referenceCamera);
    if (!demand.depth) return {};
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto slot = frozenContext->currentFrame;
    std::optional<ReferenceVisibility> visibility;
    const auto pass =
        graph.addGraphicsPass("character-reference-depth", surface_.referencePass.targets().begin(slot),
                              [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
                                  draws_.recordDepthCoverage(*frozenContext, *frozenInstances, commands,
                                                             MeshDrawEncoder::DepthCoverageMode::ReferenceDepth);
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

            const auto output = graph.addCommandPass(
                "character-reference-object-visibility",
                [this, slot, frozenInstances, camera = *surface_.referenceCamera,
                 atlas = shadows_.objectAtlas ? shadows_.objectAtlas->view()
                                              : VK_NULL_HANDLE](rhi::ICommandRecorder& commands) {
                    surface_.referencePass.recordObjects(commands, slot, *frozenInstances, camera, atlas);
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

void declareSurfaceReads(RenderGraph& graph, RenderGraph::PassId pass, const SceneGraphResources& resources,
                         const RenderGraphBlackboard& board, const std::optional<ReferenceVisibility>& visibility) {
    if (const auto mirror = mesh::optionalResource(board, planarRadiance)) graph.read(pass, *mirror);
    if (visibility) visibility->use(graph, pass);
    board.require(characterGeometry).use(graph, pass, true);
    if (const auto* shadow = board.find(characterShadow)) {
        graph.use(pass, resources.shadow, RenderGraphUsage::Sampled, false);
        if (shadow->bounds)
            graph.use(pass, *shadow->bounds, RenderGraphUsage::FragmentStorage, false);
        else
            graph.dependsOn(pass, shadow->shadowReady);
        if (shadow->objectRecords)
            graph.use(pass, *shadow->objectRecords, RenderGraphUsage::FragmentStorage, false);
        if (shadow->objectAtlas) graph.use(pass, *shadow->objectAtlas, RenderGraphUsage::Sampled, false);
    }
    const auto& buffers = board.require(sceneBuffers);
    graph.use(pass, buffers.lights, RenderGraphUsage::FragmentStorage, false);
    if (buffers.irradiance) graph.use(pass, *buffers.irradiance, RenderGraphUsage::FragmentStorage, false);
    graph.use(pass, buffers.clusterHeaders, RenderGraphUsage::FragmentStorage, false);
    graph.use(pass, buffers.clusterIndices, RenderGraphUsage::FragmentStorage, false);
}

void OpaqueAndTransparentFeature::declareSnapshot(RenderGraph& graph, const SceneGraphResources& resources,
                                                  const RenderContext& context, RenderGraphBlackboard& board) {
    const auto& geometry = board.require(characterGeometry);
    const auto& frozenContext = geometry.context;
    const auto& frozenInstances = geometry.instances;
    const auto* shadow = board.find(characterShadow);
    MeshSurfaceSnapshot snapshot;
    snapshot.visibility = declareReferenceDepth(graph, geometry, shadow ? shadow->objectAtlas : std::nullopt);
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
    overlayBegin.renderPass = surface_.snapshotPass();
    overlayBegin.framebuffer = surface_.snapshotFramebuffer(context.currentFrame);
    overlayBegin.extent = context.renderExtent;
    VkClearValue linearClear{};
    linearClear.color.float32[0] = 100000;
    VkClearValue depthClear{};
    depthClear.depthStencil = {1, 0};
    VkClearValue colorClear{};
    overlayBegin.clearValues = surface_.snapshotMultisampling
                                   ? std::vector<VkClearValue>{colorClear, depthClear, linearClear}
                                   : std::vector<VkClearValue>{colorClear, linearClear, depthClear};
    auto& snapshotSources = snapshot.sources;
    if (surface_.snapshotMultisampling) {
        std::optional<std::array<RenderGraph::ResourceId, 2>> primary;
        if (surface_.snapshotMultisampling->reusesPrimaryAttachments())
            primary = std::array<RenderGraph::ResourceId, 2>{resources.color, resources.depth};
        snapshotSources = surface_.snapshotMultisampling->importSources(graph, context.currentFrame,
                                                                        "character-opaque-source", primary);
    }
    if (surface_.surfaceRadiance)
        for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
            overlayBegin.clearValues.push_back(SurfaceRadianceCache::clearValue(kind));
    else if (surface_.singlePassOpaquePrepared)
        for (unsigned kind = 0; kind < 3; ++kind)
            overlayBegin.clearValues.push_back(VkClearValue{});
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
    auto& singlePassResources = snapshot.singlePass;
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
    auto& opaqueStorage = snapshot.storage;
    if (surface_.opaqueRadianceActive) {
        const auto slot = static_cast<unsigned>(context.currentFrame);
        const auto& buffer = surface_.opaqueRadiance->buffer(slot);
        rhi::BufferBarrierDesc state{};
        state.buffer = buffer.buffer;
        state.size = buffer.size;
        state.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        opaqueStorage = graph.importBuffer("character-opaque-radiance", state);
        const auto clear =
            graph.addCommandPass("character-opaque-radiance-clear", [this, slot](rhi::ICommandRecorder& commands) {
                surface_.opaqueRadiance->recordClear(commands, slot);
            });
        graph.use(clear, *opaqueStorage, RenderGraphUsage::Storage, true);
    }
    auto& radianceStatisticsResource = snapshot.statistics;
    auto& radianceResources = snapshot.radiance;
    RenderGraph::PassId prepass;
    if (cachedOpaque) {
        // The graphics pass clears its attachments on begin. Publish the
        // preserved images through a read-only graph node instead.
        prepass = graph.addCommandPass("character-opaque-depth", [](rhi::ICommandRecorder&) {});
        for (const auto id : {overlayDepth, snapshotColor, snapshotDepth})
            graph.use(prepass, id, RenderGraphUsage::Sampled, false);
        for (const auto& id : singlePassResources)
            graph.use(prepass, *id, RenderGraphUsage::Sampled, false);
    } else {
        prepass = graph.addGraphicsPass("character-opaque-depth", overlayBegin,
                                        [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
                                            draws_.recordOverlayDepth(*frozenContext, *frozenInstances, commands);
                                        });

        declareSurfaceReads(graph, prepass, resources, board, snapshot.visibility);
        if (opaqueStorage) graph.use(prepass, *opaqueStorage, RenderGraphUsage::FragmentStorage, true);

        if (surface_.snapshotMultisampling) {
            for (unsigned i = 0; i < 3; ++i)
                graph.attachment(prepass, snapshotSources[i],
                                 i == 1 ? RenderGraphUsage::DepthAttachment : RenderGraphUsage::ColorAttachment,
                                 i == 1 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                        : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            surface_.snapshotMultisampling->schedule(graph, context.currentFrame, context.currentFrame,
                                                     snapshotSources, {snapshotColor, snapshotDepth, overlayDepth},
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
    if (cachedOpaque) snapshot.preserved = prepass;
    board.publish(meshSurfaceSnapshot, std::move(snapshot));
    board.publish(characterReflectionInputs,
                  CharacterReflectionInputs{snapshotDepth, overlayDepth, snapshotColor,
                                            board.require(sceneBuffers).transparentIndices});
}
} // namespace azurerender
