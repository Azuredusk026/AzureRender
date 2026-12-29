#include "scenes/CharacterSceneRenderer.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/OutlineMaskLayout.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "render/RenderMath.hpp"
#include "scenes/CharacterRecordingTransform.hpp"
#include "scenes/CharacterViewFogFeature.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
using namespace internal;

bool CharacterSceneRenderer::prepareStaticDraws(const RenderContext& context, std::uint64_t previous) {
    const auto& s = *instanceSnapshot_;
    const auto& settings = s.settings;
    const auto fallback = [this] {
        staticDraws_.invalidate();
        return false;
    };
    if (!s.singlePassOpaqueActive || s.frameIndex != context.currentFrame || currentFrame_ != s.frameIndex ||
        context.currentFrame >= kMaxFramesInFlight || !context.depthTestEnabled || !context.renderExtent.width ||
        !context.renderExtent.height || s.instances.empty() || rasterizationSamples_ != VK_SAMPLE_COUNT_1_BIT ||
        context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT || settings.antiAliasing > 1 ||
        settings.diagnosticView || settings.screenSpaceReflection.enabled ||
        settings.characterPresentation.platformEnabled || referenceCamera_ || referencePass_.ready() ||
        referencePass_.hasObjects() || surfaceRadiance_ || opaqueRadianceActive_ || shadowHistory_ ||
        !s.objectShadowPages.empty() || viewFog_ || planar_ || indirectLight_ || scene_.irradianceVolume.enabled ||
        scene_.reflectionProbe.field || !s.nodeWorldOpacities.empty() || s.indirectBuffer || gizmoActive_ ||
        selectedPrimitiveIndex_ >= 0 || qaIsolationMode_ || qaEffectMode_ || snapshotMultisampling_ ||
        s.instances.size() != instancePoses_.size())
        return fallback();

    // Mesh data and material descriptors are immutable for a renderer load.
    // Pipeline rebuilds, resource replacement and scene reuse invalidate all slots.
    auto key = staticDraws_.begin();
    auto& shadow = key.shadow;
    auto& opaque = key.opaque;
    shadow.add(temporalSceneGeneration_, context.shadowImage, context.shadowImageView, context.shadowFramebuffer,
               context.shadowRenderPass, context.shadowMapSize, context.shadowFormat, context.shadowCascadeCount,
               context.faceCullingEnabled, cascadeLightViewProjections_);
    shadow.add(meshResourceCount());
    for (std::uint32_t index = 0; index < meshResourceCount(); ++index) {
        const auto& mesh = sceneMeshes_.at(index);
        if (!staticSnapshotGeometry(mesh)) return fallback();
        const auto& source = meshes_->at(index);
        shadow.add(source.vertices.buffer, source.indices.buffer, mesh.primitives.size());
        for (const auto& primitive : mesh.primitives) {
            const auto& material = mesh.materials.at(primitive.materialIndex);
            if (material.showcasePlatform > .5F) continue;
            if (!staticSnapshotMaterial(material)) return fallback();
            shadow.add(primitive.firstIndex, primitive.indexCount, primitive.materialIndex, material.doubleSided,
                       primitive.castsShadows);
            opaque.add(materialFrame().features(material), material.materialProfileVersion);
        }
    }
    // Include culled casters, instance ordering and the exact cascades used by shadow.vert.
    shadow.add(s.instances.size());
    for (const auto& instance : s.instances) {
        const auto& pose = instancePoses_.at(instance.sourceIndex);
        if (pose.pose != loadedBindPoses_.at(instance.meshKey) || pose.morph[0] != 0.F || pose.morph[1] != 0.F ||
            std::signbit(pose.morph[0]) || std::signbit(pose.morph[1]))
            return fallback();
        shadow.add(instance.sourceIndex, instance.meshKey, instance.model);
    }
    shadow.add(s.shadowViewSpans.size());
    for (const auto& spans : s.shadowViewSpans) shadow.sequence(spans);

    const auto slot = s.frameIndex;
    opaque.add(context.renderExtent, context.sceneColorFormat, context.normalFormat, context.depthFormat,
               context.shadowSampler, context.displayMaskEnabled, settings.antiAliasing, settings.renderPath,
               settings.morphWeights, snapshotFramebuffer(slot), opaqueSceneColor_[slot].image.image,
               overlaySceneDepth_[slot].image.image, overlayDepthAttachments_[slot].image,
               singlePassNormal_[slot].image.image, singlePassSsrResponse_[slot].image.image,
               singlePassSsrAmbient_[slot].image.image);
    opaque.add(viewMatrix_, samplingProjectionMatrix_, staticCamera_);
    opaque.sequence(s.visibleSpans);
    opaque.sequence(s.buffers.vertices);
    opaque.sequence(s.buffers.indices);
    opaque.sequence(packedLights_);
    // Directional lights occupy every cluster. Receiver masks and the
    // ordered GPU light records determine every entry of the four ranges.
    const auto& lights = frameLights_.lights();
    const bool directional = std::all_of(lights.begin(), lights.end(), [](const RenderLight& light) {
        return light.shape.type == LightKind::Directional;
    });
    opaque.add(directional);
    if (directional) {
        for (const auto& light : lights) {
            const auto& shape = light.shape;
            opaque.add(shape.receivers.surfaces, shape.receivers.characters,
                       shape.characterResponse.isColorBlend());
        }
    } else {
        const auto& receivers = clusteredLightGrid_->gpuReceiverData();
        opaque.sequence(receivers.headers);
        opaque.sequence(receivers.indices);
    }
    return staticDraws_.prepare(slot, previous, std::move(key)).shadow;
}

void CharacterSceneRenderer::recordScene(const RenderContext& context) {
    staticDraws_.invalidate();
    if (!instanceSnapshot_) throw std::logic_error("Direct recording requires a prepared snapshot");
    if (viewFog_) {
        RenderGraph fogGraph;
        RenderGraphBlackboard board;
        viewFog_->declarePasses(fogGraph, {}, context, board);
        const auto& [parameterResource, generated] = board.require(characterFog);
        const auto parameters = parameterResource.value();
        const auto surface = fogGraph.addPass("character-view-fog-ready");
        fogGraph.use(surface, parameters, RenderGraphUsage::FragmentStorage, false);
        if (generated) fogGraph.use(surface, *generated, RenderGraphUsage::Sampled, false);
        std::string error;
        if (!fogGraph.compile(error)) throw std::logic_error(error);
        fogGraph.execute(context.commands);
    }
    if (surfaceRadiance_ && surfaceRadiance_->statisticsEnabled()) {
        const auto& buffer = surfaceRadiance_->statisticsBuffer(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer, 0, buffer.size, VK_PIPELINE_STAGE_HOST_BIT,
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT,
                                         VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
    }
    if (!irradianceFrameBuffers_.empty()) {
        const auto& buffer = irradianceFrameBuffers_.at(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer, 0, buffer.size, VK_PIPELINE_STAGE_HOST_BIT,
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT,
                                         VK_ACCESS_SHADER_READ_BIT});
    }
    for (const auto* buffer : {&morphTargetBuffer_, &morphWeightBuffers_[context.currentFrame],
                               &jointBuffers_[context.currentFrame], &instanceBuffers_[context.currentFrame]})
        context.commands->bufferBarrier(
            {buffer->buffer, 0, buffer->size, VK_PIPELINE_STAGE_HOST_BIT,
             VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT,
             VK_ACCESS_SHADER_READ_BIT});
    if (const auto ticket = gpuTransparentTickets_[context.currentFrame]) {
        gpuTransparentSort_->record(*context.commands, *ticket);
        const auto& buffer = gpuTransparentSort_->indices(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer, 0, buffer.size, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                         VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                                         VK_ACCESS_INDEX_READ_BIT});
    }
    recordComputeSkinning(context);
    if (SceneReferenceDepthPass::active(referenceCamera_).depth) {
        context.commands->beginRenderPass(referencePass_.targets().begin(context.currentFrame));
        recordDepthCoverage(context, *instanceSnapshot_, *context.commands, DepthCoverageMode::ReferenceDepth);
        context.commands->endRenderPass();
        referencePass_.stage(context.currentFrame, SceneReferenceDepthPass::active(referenceCamera_).visibility,
                             SceneReferenceDepthPass::active(referenceCamera_).objects);
    }
    if (planar_) {
        const auto draws = freezeReflectionDraws(context.currentFrame);
        context.commands->beginRenderPass(planar_->begin(context.currentFrame));
        planar_->record(*context.commands, *draws);
        context.commands->endRenderPass();
    }
    recordShadowPass(context);
    if (!instanceSnapshot_->objectShadowPages.empty()) {
        context.commands->beginRenderPass(objectShadowAtlas_->beginDescription());
        recordObjectShadows(context, *instanceSnapshot_, *context.commands);
        context.commands->endRenderPass();
        context.commands->imageBarrier(
            {objectShadowAtlas_->image().image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
             VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
             VK_ACCESS_SHADER_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT});
    }
    if (SceneReferenceDepthPass::active(referenceCamera_).objects) {
        const auto slot = context.currentFrame;
        if (!instanceSnapshot_->objectShadowPages.empty())
            for (const auto image :
                 {referencePass_.targets().rasterImage(slot), referencePass_.targets().packedNormalImage(slot),
                  referencePass_.targets().objectIdImage(slot)})
                context.commands->imageBarrier(
                    {image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                     VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
        referencePass_.recordObjects(*context.commands, slot, *instanceSnapshot_, *referenceCamera_,
                                     objectShadowAtlas_ ? objectShadowAtlas_->view() : VK_NULL_HANDLE);
    }
    const bool reduceDepth = mainShadowNeedsTileBounds(mainLightShadowFilter_);
    context.commands->imageBarrier(
        {context.shadowImage, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
         static_cast<VkPipelineStageFlags>(reduceDepth ? VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
                                                       : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT),
         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         VK_ACCESS_SHADER_READ_BIT, depthBarrierAspects(context.shadowFormat)});
    const auto& bounds = shadowBounds_[context.currentFrame];
    if (reduceDepth) {
        context.commands->bufferBarrier({bounds->buffer().buffer, 0, bounds->depthBoundsBytes(),
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                         VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT});
        bounds->record(*context.commands);
    }
    recordShadowHistoryReady(*context.commands, static_cast<unsigned>(context.currentFrame));
    if (opaqueRadianceActive_)
        opaqueRadiance_->recordClear(*context.commands, static_cast<unsigned>(context.currentFrame));
    if (reduceDepth) {
        context.commands->bufferBarrier({bounds->buffer().buffer, 0, bounds->depthBoundsBytes(),
                                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                         VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
    }
    if (objectShadowPrepared_)
        context.commands->bufferBarrier({bounds->buffer().buffer, bounds->objectRecordsOffset(),
                                         bounds->buffer().size - bounds->objectRecordsOffset(),
                                         VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                         VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
    rhi::RenderPassBeginDesc begin{};
    begin.renderPass = snapshotPass();
    begin.framebuffer = snapshotFramebuffer(context.currentFrame);
    begin.extent = context.renderExtent;
    VkClearValue color{};
    VkClearValue linear{};
    linear.color.float32[0] = 100000;
    VkClearValue depth{};
    depth.depthStencil = {1, 0};
    begin.clearValues = snapshotMultisampling_ ? std::vector<VkClearValue>{color, depth, linear}
                                               : std::vector<VkClearValue>{color, linear, depth};
    if (surfaceRadiance_)
        for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
            begin.clearValues.push_back(SurfaceRadianceCache::clearValue(kind));
    else if (singlePassOpaquePrepared_)
        for (unsigned kind = 0; kind < 3; ++kind) begin.clearValues.push_back(VkClearValue{});
    context.commands->beginRenderPass(begin);
    recordOverlayDepth(context, *instanceSnapshot_, *context.commands);
    context.commands->endRenderPass();
    if (instanceSnapshot_->singlePassOpaqueActive) {
        const auto slot = context.currentFrame;
        for (const auto image : {singlePassNormal_[slot].image.image, singlePassSsrResponse_[slot].image.image,
                                 singlePassSsrAmbient_[slot].image.image})
            context.commands->imageBarrier(
                {image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1,
                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
        context.commands->imageBarrier(
            {overlayDepthAttachments_[slot].image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
             VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
             VK_ACCESS_SHADER_READ_BIT, depthBarrierAspects(context.depthFormat)});
    }
    if (opaqueRadianceActive_)
        opaqueRadiance_->recordPublish(*context.commands, static_cast<unsigned>(context.currentFrame));
    if (snapshotMultisampling_)
        snapshotMultisampling_->recordResolve(*context.commands, context.currentFrame, context.currentFrame);
    if (surfaceRadiance_)
        for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
            context.commands->imageBarrier(
                {surfaceRadiance_->texture(context.currentFrame, kind).image.image,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1,
                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});

    if (surfaceRadiance_ && surfaceRadiance_->statisticsEnabled()) {
        const auto& buffer = surfaceRadiance_->statisticsBuffer(context.currentFrame);
        context.commands->bufferBarrier({buffer.buffer, 0, buffer.size, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                                         VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
    }
    if (screenReflectionPrepared() && reflectionActive_[context.currentFrame]) {
        const auto slot = context.currentFrame;
        if (screenReflectionTemporalPrepared()) {
            context.commands->imageBarrier(
                {overlayDepthAttachments_[slot].image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                 VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, depthBarrierAspects(context.depthFormat)});
            motion_.encoder().recordToFramebuffer(*context.commands, slot, reflectionMotionFramebuffer(slot),
                                                  context.renderExtent, motion_.reflections());
            context.commands->imageBarrier(
                {motion_.target()->image().image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_SHADER_READ_BIT});
        }
        if (projectedHistoryLayerPass_) {
            context.commands->imageBarrier(
                {overlaySceneDepth_[slot].image.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_SHADER_READ_BIT});
            context.commands->beginRenderPass(projectedHistoryLayerBegin(context));
            recordMainDraws(context, MainStage::Transparent, instanceSnapshot_.get(), 0,
                            static_cast<std::size_t>(-1), context.commands, nullptr, true);
            context.commands->endRenderPass();
        }
        for (const auto image : {overlaySceneDepth_[slot].image.image, opaqueSceneColor_[slot].image.image})
            context.commands->imageBarrier(
                {image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1,
                 VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                 VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
        if (projectedReflectionHistoryPrepared_ && reflectionHistoryAvailable(slot)) {
            const auto publishPrevious = [&](VkImage image) {
                context.commands->imageBarrier(
                    {image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1,
                     VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                     VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT});
            };
            publishPrevious(opaqueSceneColor_[reflectionHistorySlot_].image.image);
            if (projectedHistoryLayerPass_)
                publishPrevious(projectedHistoryLayer_[reflectionHistorySlot_].image.image);
        } else if (projectedHistoryLayerPass_ && currentProjectedLayer(sceneMeshes_)) {
            context.commands->imageBarrier(
                {projectedHistoryLayer_[slot].image.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_ACCESS_SHADER_READ_BIT});
        }
        recordScreenReflection(*context.commands, slot,
                               {overlaySceneDepth_[slot].view, opaqueSceneColor_[slot].view,
                                context.renderExtent.width, context.renderExtent.height},
                               reflectionViews_[slot], reflectionSettings_[slot]);
    }

    if (instanceSnapshot_->buffers.outlineMaskImage) {
        rhi::RenderPassBeginDesc mask{};
        mask.renderPass = outlineMaskPass_;
        mask.framebuffer = instanceSnapshot_->buffers.outlineMaskFramebuffer;
        mask.extent = instanceSnapshot_->buffers.outlineMaskExtent;
        mask.clearValues = {VkClearValue{}};
        context.commands->beginRenderPass(mask);
        recordOutlineMask(context, *instanceSnapshot_, *context.commands);
        context.commands->endRenderPass();
    }
    if (mainDepthSplitActive(context)) {
        const auto recording = occlusion_.bind(context.currentFrame);
        auto& commands = *context.commands;
        commands.beginRenderPass(occlusion_.depthPass(mainPassDescription(context)));
        recordDepthCoverage(context, *instanceSnapshot_, commands, DepthCoverageMode::MainPrefill,
                            context.submissionCounters);
        commands.endRenderPass();
        occlusion_.recordAfterDepth(commands, recording, occlusionAttachments(context));
    }
    if (radianceSelection_.active(context.currentFrame, mainDepthSplitActive(context))) {
        const auto selection =
            radianceSelection_.bind(context.currentFrame, context.sceneDepthImage, context.sceneDepthView,
                                    graphics_.view().layout, sampling_.copyPipeline(), sampling_.commitPipeline(),
                                    sceneBindings_.sets(), bindlessTextures_ ? 1 : totalMaterialCount());
        const auto& predicate = surfaceRadiance_->selectionBuffer(static_cast<unsigned>(context.currentFrame));
        context.commands->bufferBarrier({predicate.buffer, 0, predicate.size, VK_PIPELINE_STAGE_HOST_BIT,
                                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT,
                                         VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
        radianceSelection_.recordDepthCopy(*context.commands, selection);
        context.commands->beginRenderPass(radianceSelection_.validationDescription(selection));
        recordDepthCoverage(context, *instanceSnapshot_, *context.commands,
                            DepthCoverageMode::RadianceValidation);
        context.commands->endRenderPass();
        radianceSelection_.record(*context.commands, selection);
    }

    recordMainPass(context);
}

RenderGraph::PassId CharacterSceneRenderer::declareLocalLighting(
    RenderGraph& graph, const SceneGraphResources& resources, const RenderContext& context,
    rhi::VulkanLocalReadPass::Draw draw, rhi::VulkanLocalReadPass::Draw after) {
    const auto& settings = *context.renderSettings;
    rhi::VulkanLocalReadPass::Target target{
        context.renderExtent,    context.sceneColorImages,         context.sceneColorViews,
        context.sceneDepthImage, context.sceneDepthAttachmentView, {},
        context.currentFrame};
    const auto clear = mainPassDescription(context).clearValues;
    if (clear.size() != target.clear.size()) throw std::logic_error("Missing material attachments");
    std::copy(clear.begin(), clear.end(), target.clear.begin());
    PassGroupMode mode;
    switch (settings.renderPath) {
    case RenderSettings::RenderPath::Traditional: mode = PassGroupMode::SeparatePasses; break;
    case RenderSettings::RenderPath::Subpasses: mode = PassGroupMode::SubpassGroup; break;
    case RenderSettings::RenderPath::DynamicRendering: mode = PassGroupMode::DynamicLocalReadGroup; break;
    default: throw std::invalid_argument("Unknown material lighting path");
    }
    auto* owner = localPass_.get();
    auto recording = std::make_shared<rhi::VulkanLocalReadPass::Recording>();
    recording->target = target;
    recording->report = context.localReadReport;
    const std::array<float, 4> controls{settings.localLightStrength, static_cast<float>(settings.localLightView),
        settings.diffuseBandThreshold, settings.sceneLightingEnabled ? 1.F : 0.F};
    rhi::ImageBarrierDesc initial{};
    initial.image = owner->radiance(target);
    const auto radiance = graph.importImage("material-radiance", initial);
    const auto group = graph.addPassGroup("Material lighting", mode, context.localReadEnabled);
    const auto material = graph.addGroupPass(group, "character-material",
        [owner, recording, draw = std::move(draw)](auto& commands, const auto& plan, auto) {
            owner->recordMaterial(commands, *recording, plan.handoffs.front(), draw);
        });
    const auto lighting = graph.addGroupPass(group, "character-local-lighting",
        [owner, recording, controls, counters = context.submissionCounters,
         after = std::move(after)](auto& commands, const auto& plan, auto) {
            owner->recordLighting(commands, *recording, plan.handoffs.front(), controls);
            if (counters) ++counters->drawCalls;
            if (after) after(commands);
        });
    const auto layout = mode == PassGroupMode::SeparatePasses ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                                              : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    for (const auto input : {radiance, resources.normal}) {
        // Dynamic rendering discards the private radiance attachment in its local-read layout.
        const bool staysLocal = input == radiance && mode == PassGroupMode::DynamicLocalReadGroup;
        graph.attachment(material, input, RenderGraphUsage::ColorAttachment,
                         staysLocal ? VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR : layout);
        graph.use(lighting, input, RenderGraphUsage::LocalReadInput, false);
    }
    graph.attachment(lighting, resources.color, RenderGraphUsage::ColorAttachment,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return material;
}

void CharacterSceneRenderer::recordMainPass(const RenderContext& context) {
    rhi::ICommandRecorder& commands = *context.commands;
    if (localPass_) {
        // Legacy direct recording uses the same layout and handoff compiler.
        RenderGraph graph;
        SceneGraphResources targets{};
        rhi::ImageBarrierDesc image{};
        image.image = context.sceneColorImages[0];
        targets.color = graph.importImage("scene-color", image);
        image.image = context.sceneColorImages[1];
        targets.normal = graph.importImage("scene-normal", image);
        declareLocalLighting(graph, targets, context, [&](rhi::ICommandRecorder& recorder) {
            recordMainDraws(context, MainStage::All, instanceSnapshot_.get(), 0, static_cast<std::size_t>(-1),
                            &recorder);
        }, {});
        std::string error;
        if (!graph.compile(error)) throw std::logic_error(error);
        graph.execute(&commands);
    } else {
        commands.beginRenderPass(mainPassDescription(context));
        recordMainDraws(context, MainStage::All, instanceSnapshot_.get());
        commands.endRenderPass();
    }
    finishMaterialDraws(context, commands);
}

void CharacterSceneRenderer::finishMaterialDraws(const RenderContext& context, rhi::ICommandRecorder& commands) {
    if (surfaceRadiance_)
        surfaceRadiance_->recordStatisticsReady(commands, static_cast<unsigned>(context.currentFrame));
    recordShadowHistoryReadback(commands, static_cast<unsigned>(context.currentFrame));
    if (context.gpuTimingEnabled) {
        commands.writeTimestamp(context.timestampQueryPool, 2, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    }
}

rhi::RenderPassBeginDesc CharacterSceneRenderer::mainPassDescription(const RenderContext& context) const {
    std::array<VkClearValue, 3> clearValues{};
    clearValues[0].color.float32[0] = 0.035F;
    clearValues[0].color.float32[1] = 0.055F;
    clearValues[0].color.float32[2] = 0.075F;
    clearValues[0].color.float32[3] = 1.0F;
    clearValues[1].depthStencil = {1.0F, 0};
    clearValues[2].color.float32[0] = 0.5F;
    clearValues[2].color.float32[1] = 0.5F;
    clearValues[2].color.float32[2] = 1.0F;
    clearValues[2].color.float32[3] = 0.0F;
    rhi::RenderPassBeginDesc renderPassInfo{};
    renderPassInfo.renderPass = mainDepthSplitActive(context) ? occlusion_.colorPass() : context.sceneRenderPass;
    renderPassInfo.framebuffer = context.sceneFramebuffer;
    renderPassInfo.extent = context.renderExtent;
    renderPassInfo.clearValues.assign(clearValues.begin(), clearValues.end());
    if (context.displayMaskEnabled) {
        VkClearValue mask{};
        mask.color.float32[0] = 1;
        renderPassInfo.clearValues.push_back(mask);
    }
    return renderPassInfo;
}

} // namespace azurerender
