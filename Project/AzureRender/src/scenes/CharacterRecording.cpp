#include "scenes/CharacterSceneRenderer.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/MotionVectorTarget.hpp"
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
    if (!context.commands || !instanceSnapshot_) throw std::logic_error("Scene recording requires a prepared frame");
    // Immediate users supply their own attachments. Use the exact same feature
    // graph as the view pipeline, without retaining cross-submission history.
    staticDraws_.invalidate();
    RenderGraph graph;
    const auto attachment = [&](const char* name, VkImage image, VkImageView view,
                            VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT) {
        if (!image) return graph.addResource(name);
        rhi::ImageBarrierDesc state{};
        state.image = image;
        state.aspectMask = aspect;
        return graph.importImage(name, state, view);
    };
    SceneGraphResources inputs{
        attachment("scene-color", context.sceneColorImages[0], context.sceneColorViews[0]),
        attachment("scene-depth", context.sceneDepthImage, context.sceneDepthView, depthBarrierAspects(context.depthFormat)),
        attachment("scene-normal", context.sceneColorImages[1], context.sceneColorViews[1]),
        attachment("shadow-map", context.shadowImage, context.shadowImageView, depthBarrierAspects(context.shadowFormat))};
    if (context.displayMaskEnabled)
        inputs.displayMask = attachment("display-mask", context.sceneColorImages[2], context.sceneColorViews[2]);
    if (const auto* motion = context.motionOutput) {
        inputs.motion = attachment("motion", motion->image().image, motion->view());
        inputs.motionSurfaceDepth = attachment("motion-depth", motion->surfaceDepthImage().image, motion->surfaceDepthView());
    }
    registerPasses(graph, inputs, context);
    std::string error;
    if (!graph.compile(error)) throw std::logic_error(error);
    graph.execute(context.commands, {}, true);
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
