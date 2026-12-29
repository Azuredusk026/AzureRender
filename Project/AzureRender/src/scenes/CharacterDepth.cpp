#include "scenes/mesh/MeshDrawEncoder.hpp"
#include "scenes/mesh/OutlineAndPostFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "scenes/mesh/ViewFogResources.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/ScreenSpaceReflection.hpp"
#include "render/RenderMath.hpp"
#include "assets/MaterialOrigin.hpp"
#include "assets/MaterialFrame.hpp"
#include "render/OutlineMaskLayout.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "render/scene_passes/SceneOutlinePass.hpp"
#include "scene/TransformParity.hpp"
#include "scenes/CharacterRecordingTransform.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <vector>

namespace azurerender {
using namespace internal;

SceneOcclusionPass::Attachments MeshDrawEncoder::occlusionAttachments(const RenderContext& context, bool singlePass) const {
    return {context.scenePassDescription.get(),
            context.sceneFramebuffer,
            context.sceneDepthImage,
            context.sceneDepthView,
            context.sceneColorImages,
            context.renderExtent,
            context.rasterizationSamples,
            context.depthTestEnabled,
            singlePass};
}

bool MeshDrawEncoder::mainDepthSplitActive(const RenderContext& context, bool singlePass) const {
    return !outlineFeature_.usesLocalPass() && occlusion_.prepared(context.currentFrame) &&
           occlusion_.active(context.currentFrame, occlusionAttachments(context, singlePass));
}

rhi::RenderPassBeginDesc MeshDrawEncoder::mainPassDescription(const RenderContext& context, bool singlePass) const {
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
    renderPassInfo.renderPass = mainDepthSplitActive(context, singlePass) ? occlusion_.colorPass() : context.sceneRenderPass;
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

void MeshDrawEncoder::recordOverlayDepth(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                                         rhi::ICommandRecorder& commands) {
    bool depthShell = false;
    bool refractive = false;
    bool compositeReceiver = false;
    bool colorRequired = screenSpaceReflectionActive(
        snapshot.settings.screenSpaceReflection, snapshot.settings.sceneLightingEnabled, snapshot.draw.isolation,
        !(snapshot.draw.effect == 5 && !snapshot.draw.effectEnabled));
    bool sampled = colorRequired || fog_ != nullptr;
    if (snapshot.settings.sceneLightingEnabled && snapshot.settings.nprLighting.enabled &&
        !(snapshot.draw.effect == 4 && !snapshot.draw.effectEnabled)) {
        sampled |= snapshot.draw.screenRim || snapshot.draw.materialRim;
    }
    for (const auto& span : snapshot.visibleSpans) {
        const auto& mesh = inventory_.meshes.at(span.meshKey);
        for (const auto& material : mesh.materials) {
            refractive |= (material.materialFeatures & MaterialFeatureSceneRefraction) != 0;
            sampled |= material.nprDiffuse.screenLightingNormal;
            colorRequired |= material.nprDiffuse.screenLightingNormal;
            sampled |= (material.materialFeatures &
                        (MaterialFeatureBrowOverlay | MaterialFeatureSceneTint | MaterialFeatureSceneRefraction |
                         MaterialFeatureUnlitTextureLayers)) != 0;
            colorRequired |=
                (material.materialFeatures & (MaterialFeatureSceneRefraction | MaterialFeatureSceneTint)) != 0 ||
                opaqueSurfaceOverlay(material);
            compositeReceiver |= material.multiplyReceiver != AssetMaterial::MultiplyReceiver::Unrestricted;
            depthShell |= material.outlineSurface.present && material.outlineSurface.depthPrepass;
        }
    }
    if (!sampled && !compositeReceiver && !depthShell && !snapshot.singlePassOpaqueActive) return;
    colorRequired |= compositeReceiver || snapshot.singlePassOpaqueActive;
    if (refractive && snapshot.settings.characterPresentation.backgroundEnabled) {
        const auto& pipelines = bindings_.graphics.view();
        const auto index =
            bindings_.bindlessTextures ? context.currentFrame : context.currentFrame * inventory_.materials.size();
        commands.setViewport(static_cast<float>(context.renderExtent.width),
                             static_cast<float>(context.renderExtent.height));
        commands.setScissor(context.renderExtent);
        commands.bindPipeline(pipelines.snapshotBackground);
        commands.bindDescriptorSet(pipelines.layout, bindings_.descriptors.sets().at(index));
        commands.draw(3);
        if (auto* counters = context.submissionCounters) {
            ++counters->pipelineBinds;
            ++counters->descriptorSetBinds;
            ++counters->drawCalls;
        }
    }
    if (colorRequired && context.depthTestEnabled)
        recordDepthCoverage(context, snapshot, commands, DepthCoverageMode::SnapshotPrefill);
    recordDepthCoverage(context, snapshot, commands,
                        colorRequired ? DepthCoverageMode::SnapshotColor : DepthCoverageMode::SnapshotDepth);
    if (colorRequired && surface_.surfaceOverlays.enabled())
        recordSurfaceOverlays(snapshot, commands, SceneSurfaceOverlays::Target::Snapshot);
    if (depthShell && !colorRequired)
        outlineFeature_.recordOutlineShells(context, snapshot, commands, snapshot.visibleSpans,
                                            OutlineAndPostFeature::OutlineShellPass::SnapshotDepth);
}

void MeshDrawEncoder::recordDepthCoverage(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                                          rhi::ICommandRecorder& commands, DepthCoverageMode mode,
                                          SceneSubmissionCounters* counters) {
    const bool validation = mode == DepthCoverageMode::RadianceValidation;
    const bool outputDepth = mode == DepthCoverageMode::OutputDepth;
    const bool referenceDepth = mode == DepthCoverageMode::ReferenceDepth;
    const bool visibilityInputs = referenceDepth && snapshot.draw.referenceNormalAxes.has_value();
    const float normalAxes = static_cast<float>(snapshot.draw.referenceNormalAxes.value_or(0));
    const bool mainPrefill = mode == DepthCoverageMode::MainPrefill;
    const bool prefill = mainPrefill || mode == DepthCoverageMode::SnapshotPrefill;
    const bool colorRequired = mode == DepthCoverageMode::SnapshotColor;
    commands.bindVertexStream(1, inventory_.gpu->white(), 0);
    const auto& prefillPipelines =
        mainPrefill ? bindings_.graphics.view().depth.mainPrefill : bindings_.graphics.view().depth.snapshotPrefill;
    const auto& coveredPrefillPipelines =
        mainPrefill ? bindings_.graphics.view().depth.mainCovered : bindings_.graphics.view().depth.snapshotCovered;
    commands.setViewport(static_cast<float>(context.renderExtent.width),
                         static_cast<float>(context.renderExtent.height));
    commands.setScissor(context.renderExtent);
    if (bindings_.bindlessTextures) {
        commands.bindDescriptorSet(bindings_.graphics.view().layout,
                                   bindings_.descriptors.sets()[context.currentFrame]);
        if (counters) ++counters->descriptorSetBinds;
    }
    // The reference depth clip interval is independent of the main camera's device depth.
    std::vector<scene::InstanceSpan> referenceSpans;
    if (referenceDepth) referenceSpans = scene::visibleInstanceSpans(snapshot.instances);
    const auto& spans = referenceDepth ? referenceSpans : snapshot.visibleSpans;
    const bool stencilEnabled = referenceDepth && surface_.referencePass.targets().stencilEnabled();
    const auto recordSpan = [&](std::size_t spanIndex, bool respectStencil) {
        const auto& span = spans[spanIndex];
        const auto key = span.meshKey, first = span.firstInstance, count = span.instanceCount;
        const auto& mesh = inventory_.meshes.at(key);
        const auto& range = inventory_.materials.range(key);
        const auto textureBase = range.textureBase;
        const auto materialBase = range.first;
        commands.bindVertexBuffer(snapshot.buffers.vertices.at(key), 0);
        commands.bindIndexBuffer(snapshot.buffers.indices.at(key), 0);
        for (const auto& primitive : mesh.primitives) {
            const auto& m = mesh.materials[primitive.materialIndex];
            if (m.alphaMode == AssetAlphaMode::Blend || m.materialClass == AssetMaterialClass::Overlay) continue;
            if (stencilEnabled &&
                (m.referenceDepthStencil == AssetMaterial::ReferenceDepthStencil::Respect) != respectStencil)
                continue;
            if (referenceDepth && m.alphaMode == AssetAlphaMode::Mask &&
                (m.materialFeatures & MaterialFeatureEyeRadialSurface) != 0)
                throw std::invalid_argument(
                    "Scene reference depth requires an authored coverage texture coordinate");
            if (validation) {
                const auto pi = static_cast<std::size_t>(&primitive - mesh.primitives.data());
                if (!SceneRadianceSelection::accepts(m) ||
                    !snapshot.buffers.conservative.complete(first, count, pi))
                    continue;
            }

            if (!mainPrefill && !referenceDepth && !outputDepth && m.nprDiffuse.screenLightingNormal) continue;
            if (prefill && m.alphaMode != AssetAlphaMode::Opaque) continue;
            if (mainPrefill &&
                (m.materialFeatures & (MaterialFeatureSceneTint | MaterialFeatureMultiplyComposite)) != 0)
                continue;
            if (m.showcasePlatform > .5F && !snapshot.settings.characterPresentation.platformEnabled) continue;
            const bool mirrored = primitiveMirroredTransform(snapshot.instances.at(first).model, snapshot.gizmo,
                                                             &primitive - mesh.primitives.data());
            // Radial eyes can transform the alpha-test UV before coverage.
            const bool simpleDepth =
                outputDepth || (!colorRequired && !(m.alphaMode == AssetAlphaMode::Mask &&
                                   (m.materialFeatures & MaterialFeatureEyeRadialSurface) != 0));
            const bool ordinaryColor =
                colorRequired && ordinaryOpaqueMaterial(m) && snapshot.draw.samples == VK_SAMPLE_COUNT_1_BIT;
            const auto classPipeline = outputDepth ? VK_NULL_HANDLE : bindings_.sampling.materialClassPipeline(m, mirrored, true);
            const bool classColor =
                colorRequired && !ordinaryOpaqueMaterial(m) && fullyCoveredClassMaterial(m, 1.F) &&
                snapshot.draw.samples == VK_SAMPLE_COUNT_1_BIT && classPipeline != VK_NULL_HANDLE;
            const auto depthPipeline =
                prefill ? prefillPipelines[m.doubleSided ? 2
                                           : mirrored    ? 1
                                                         : 0]
                : simpleDepth
                    ? (m.coverageTexture.present ? bindings_.graphics.view().depth.snapshotCoverage
                                                 : bindings_.graphics.view().depth.snapshotOnly)[m.doubleSided ? 2
                                                                                                 : mirrored    ? 1
                                                                                                               : 0]
                : ordinaryOpaqueMaterial(m)
                    ? bindings_.sampling.snapshots()[surfaceFacingIndex(m.doubleSided, mirrored)]
                : (m.materialFeatures & MaterialFeatureHairPixelIntegral)
                    ? hairIntegralPipeline(m, mirrored, true, snapshot.draw.samples)
                : classPipeline
                    ? classPipeline
                    : bindings_.graphics.view().depth.overlay[surfaceFacingIndex(m.doubleSided, mirrored)];
            if (referenceDepth) {
                const auto& pipelines = visibilityInputs ? bindings_.graphics.view().depth.visibility
                                                         : bindings_.graphics.view().depth.reference;
                const auto stencilRole = stencilEnabled ? static_cast<std::size_t>(m.referenceDepthStencil) : 0;
                commands.bindPipeline(pipelines[stencilRole][m.doubleSided ? 2 : mirrored ? 1 : 0]);
            } else if (!prefill && !ordinaryColor && !classColor)
                commands.bindPipeline(bindings_.sampling.materialUvPipeline(
                    m, validation
                           ? bindings_.sampling.radianceValidation()[surfaceFacingIndex(m.doubleSided, mirrored)]
                           : (simpleDepth ? depthPipeline
                                          : bindings_.sampling.materialLightingPipeline(m, depthPipeline))));
            const auto set = bindings_.bindlessTextures ? context.currentFrame
                                                        : context.currentFrame * inventory_.materials.size() +
                                                              materialBase + primitive.materialIndex;
            if (!bindings_.bindlessTextures) {
                commands.bindDescriptorSet(bindings_.graphics.view().layout, bindings_.descriptors.sets()[set]);
                if (counters) ++counters->descriptorSetBinds;
            }
            if (counters && !prefill && !ordinaryColor && !classColor) ++counters->pipelineBinds;
            auto material = snapshot.draw.material.push(m, materialBase + primitive.materialIndex);
            if (visibilityInputs) {
                const auto& hair = m.projectedHairRamp;
                float normalMode = hair.present ? (hair.materialSnapshotNormal ? 2.F : 1.F) : 0.F;
                if (m.sampledReferenceNormal) normalMode = 3.F;
                if (m.geometricReferenceNormal) normalMode = 4.F;
                if (m.hairPointMipReferenceNormal) {
                    normalMode = 5.F;
                    const float maximumBias = context.descriptorLimits.maxSamplerLodBias;
                    // The reference visibility shader consumes the first style lane as the sampler bias.
                    material.styleParameters[0] =
                        std::clamp(m.textureSettings[1].mipBias, -maximumBias, maximumBias);
                }
                material.hairParameters = {normalMode, hair.surfaceNormalScale, hair.tangentSign, normalAxes};
            }
            float lastGain = -1.F;
            mesh::MorphPushConstants morph{};
            morph.weights = snapshot.settings.morphWeights;
            morph.textureBaseIndex = textureBase + primitive.materialIndex * mesh::kMaterialTextureSlots;
            if (m.outlineSurface.projectSurface) morph.weights[1] = snapshot.settings.antiAliasing == 2 ? 2.F : 1.F;
            morph.gizmoTransform = primitiveGizmoTransform(snapshot.gizmo, &primitive - mesh.primitives.data());
            VkPipeline boundPrefill = VK_NULL_HANDLE;
            snapshot.forEachMaterialRun(
                primitive.nodeIndex, primitive.materialIndex, first, count, colorRequired,
                [&](const PrimitiveOpacityRun& run, float gain) {
                    if (run.opacity == 0 || (validation && run.opacity != 1.F)) return;
                    if (lastGain != gain) {
                        material.emissiveStrength = m.emissiveStrength * gain;
                        commands.pushConstants(bindings_.graphics.view().layout,
                                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                               &material, sizeof(material));
                        if (counters) ++counters->pushConstantUpdates;
                        lastGain = gain;
                    }
                    if (prefill) {
                        const auto facing = m.doubleSided ? 2 : mirrored ? 1 : 0;
                        const auto selected =
                            snapshot.draw.samples == VK_SAMPLE_COUNT_1_BIT && fullyCoveredPrefill(m, run.opacity)
                                ? coveredPrefillPipelines[facing]
                                : depthPipeline;
                        if (selected != boundPrefill) {
                            commands.bindPipeline(selected);
                            boundPrefill = selected;
                            if (counters) ++counters->pipelineBinds;
                        }
                    } else if (ordinaryColor) {
                        const auto selected = bindings_.sampling.materialLightingPipeline(
                            m, bindings_.sampling.ordinaryOpaquePipeline(m, mirrored, true, run.opacity));
                        if (selected != boundPrefill) {
                            commands.bindPipeline(selected);
                            boundPrefill = selected;
                            if (counters) ++counters->pipelineBinds;
                        }
                    } else if (classColor) {
                        const auto selected = bindings_.sampling.materialLightingPipeline(
                            m, bindings_.sampling.materialClassPipeline(m, mirrored, true, run.opacity));
                        if (selected != boundPrefill) {
                            commands.bindPipeline(selected);
                            boundPrefill = selected;
                            if (counters) ++counters->pipelineBinds;
                        }
                    }
                    if (surface_.surfaceRadiance && !referenceDepth) {
                        const auto first = primitive.firstIndex <= UINT32_MAX &&
                                                   primitive.indexCount <= UINT32_MAX - primitive.firstIndex
                                               ? static_cast<std::uint32_t>(primitive.firstIndex)
                                               : UINT32_MAX;
                        std::memcpy(&morph.weights[0], &first, 4);
                    }
                    if (snapshot.draw.opaqueRadiance &&
                        ((ordinaryColor && opaqueRadianceMaterial(m, run.opacity)) ||
                         (classColor && reusableFabric(m, run.opacity)))) {
                        const std::uint32_t firstIndex = primitive.firstIndex;
                        std::memcpy(&morph.weights[0], &firstIndex, 4);
                        std::memcpy(&morph.weights[1], &snapshot.draw.width, 4);
                    }
                    morph.nodeOpacity = run.opacity;
                    commands.pushConstants(bindings_.graphics.view().layout,
                                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                           sizeof(material), &morph, sizeof(morph));
                    if (counters) ++counters->pushConstantUpdates;
                    if (validation) {
                        // The shader consumes one slot per push. Each instance needs its own draw.
                        const auto pi = static_cast<std::size_t>(&primitive - mesh.primitives.data());
                        constexpr std::uint32_t stride = sizeof(VkDrawIndexedIndirectCommand);
                        for (std::uint32_t i = 0; i < run.instanceCount; ++i) {
                            const auto slot = snapshot.buffers.conservative.slot(run.firstInstance + i, pi);
                            commands.pushConstants(bindings_.graphics.view().layout,
                                                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 136,
                                                   &slot, sizeof(slot));
                            commands.drawIndexedIndirect(snapshot.buffers.conservativeIndirect,
                                                         VkDeviceSize(slot) * stride, 1, stride);
                        }
                        if (counters) {
                            counters->pushConstantUpdates += run.instanceCount;
                            counters->indirectDrawCalls += run.instanceCount;
                            counters->drawCalls += run.instanceCount;
                        }
                    } else {
                        commands.drawIndexed(
                            primitive.indexCount, primitive.firstIndex, run.instanceCount,
                            materialOriginFirstInstance(m, snapshot, run.firstInstance, run.instanceCount));
                        if (counters) ++counters->drawCalls;
                    }
                });
        }
        // Finish this resource's depth footprint before a later resource can
        // contribute background colors or normals behind the expanded shell.
        if (colorRequired)
            outlineFeature_.recordOutlineShells(context, snapshot, commands, spans,
                                                OutlineAndPostFeature::OutlineShellPass::SnapshotDepth, counters,
                                                spanIndex);
    };
    for (std::size_t spanIndex = 0; spanIndex < spans.size(); ++spanIndex)
        recordSpan(spanIndex, false);
    // Resolve the nearest ordinary or protected surface before any respecting draw.
    if (stencilEnabled)
        for (std::size_t spanIndex = 0; spanIndex < spans.size(); ++spanIndex)
            recordSpan(spanIndex, true);
    if (referenceDepth)
        outlineFeature_.recordOutlineShells(context, snapshot, commands, spans,
                                            OutlineAndPostFeature::OutlineShellPass::ReferenceDepth);
}

VkPipeline MeshDrawEncoder::hairIntegralPipeline(const AssetMaterial& material, bool mirrored, bool snapshot,
                                                 VkSampleCountFlagBits samples) const {
    if (samples == VK_SAMPLE_COUNT_1_BIT)
        return bindings_.sampling.hairIntegralPipeline(material, mirrored, snapshot);
    const auto facing = surfaceFacingIndex(material.doubleSided, mirrored);
    if (snapshot) return bindings_.graphics.view().depth.overlay[facing];
    return (material.alphaMode == AssetAlphaMode::Blend ? bindings_.graphics.view().surfaces.blend
                                                        : bindings_.graphics.view().surfaces.opaque)[facing];
}

void MeshDrawEncoder::recordSurfaceOverlays(const SceneInstanceSnapshot& snapshot, rhi::ICommandRecorder& commands,
                                            SceneSurfaceOverlays::Target target,
                                            SceneSubmissionCounters* counters) {
    surface_.surfaceOverlays.record(
        target, commands, snapshot.buffers, snapshot.visibleSpans,
        [this](std::uint32_t key) -> SceneSurfaceOverlays::MeshView {
            const auto& range = inventory_.materials.range(key);
            return {inventory_.meshes.at(key), range.textureBase, range.first};
        },
        [&](const SceneSurfaceOverlays::MeshView& view, const AssetPrimitive& primitive, std::uint32_t first,
            std::uint32_t count) {
            drawPrimitive(commands, view.asset, primitive, primitive.firstIndex, count, first, view.textureBase,
                          view.materialBase, counters, snapshot, target == SceneSurfaceOverlays::Target::Snapshot);
        });
}

} // namespace azurerender
