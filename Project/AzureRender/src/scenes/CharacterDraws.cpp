#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/MaterialFrame.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/MaterialSampling.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "render/RenderMath.hpp"
#include "scene/TransformParity.hpp"
#include "scenes/CharacterRecordingTransform.hpp"
#include "scenes/CharacterViewFogFeature.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace azurerender {
using namespace internal;

void CharacterSceneRenderer::recordMainDraws(const RenderContext& context, MainStage stage,
                                             const SceneInstanceSnapshot* snapshot, std::size_t firstTransparent,
                                             std::size_t transparentCount,
                                             rhi::ICommandRecorder* recordingCommands,
                                             SceneSubmissionCounters* recordingCounters,
                                             bool projectedHistoryLayer) {
    if (snapshot == nullptr) throw std::logic_error("Main recording requires an instance snapshot");
    if (firstTransparent > snapshot->visibleIndices.size())
        throw std::out_of_range("Transparent recording range");
    const auto transparentEnd =
        firstTransparent + std::min(transparentCount, snapshot->visibleIndices.size() - firstTransparent);
    rhi::ICommandRecorder& commands = recordingCommands != nullptr ? *recordingCommands : *context.commands;
    auto* counters = recordingCommands != nullptr ? recordingCounters : context.submissionCounters;

    commands.setViewport(static_cast<float>(context.renderExtent.width),
                         static_cast<float>(context.renderExtent.height));
    commands.setScissor(context.renderExtent);

    // The global texture array serves every pipeline in this pass, so one
    // bind at the top replaces the per-primitive table switches.
    if (bindlessTextures_) {
        commands.bindDescriptorSet(graphics_.view().layout, sceneBindings_.sets()[context.currentFrame]);
        if (counters != nullptr) {
            ++counters->descriptorSetBinds;
        }
    }

    const auto& settings = snapshot->settings;
    const bool opaque = stage != MainStage::Transparent;
    if (opaque && settings.characterPresentation.backgroundEnabled) {
        commands.bindPipeline(graphics_.view().background);
        if (counters) ++counters->pipelineBinds;
        if (!bindlessTextures_) {
            const std::size_t backgroundDescriptorIndex = context.currentFrame * totalMaterialCount();
            commands.bindDescriptorSet(graphics_.view().layout, sceneBindings_.sets()[backgroundDescriptorIndex]);
            if (counters != nullptr) {
                ++counters->descriptorSetBinds;
            }
        }
        commands.draw(3);
        if (counters) ++counters->drawCalls;
    }
    bool replaySurfaceOverlays = false;
    if (opaque) {
        if (snapshot->singlePassOpaqueActive) {
            recordSinglePassOpaqueResolve(context, *snapshot, commands, counters);
        } else if (settings.sceneLightingEnabled && context.depthTestEnabled && !mainDepthSplitActive(context))
            recordDepthCoverage(context, *snapshot, commands, DepthCoverageMode::MainPrefill, counters);
        const bool ssrComputedForFrame = reflectionActive_[snapshot->frameIndex];
        bool screenRim = false, materialRim = false;
        if (snapshot->singlePassOpaqueActive && snapshot->settings.nprLighting.enabled) {
            using Mode = LightShape::CharacterResponse::SpecialMode;
            for (const auto& light : frameLights_.lights()) {
                const auto& response = light.shape.characterResponse;
                if (!response.present || !light.shape.receivers.characters || light.intensity <= 0.F) continue;
                screenRim |= response.specialMode == Mode::ScreenRim;
                materialRim |= response.specialMode == Mode::MaterialRim;
            }
        }
        // The snapshot flags only winning fragments that need scene depth.
        // Resolve leaves those pixels open for the original strict LESS pass.
        const auto drawInMain = [&](const AssetMaterial& m) {
            if (mainOnlyOpaqueMaterial(m, ssrComputedForFrame)) return true;
            if (!(screenRim || materialRim) || m.alphaMode == AssetAlphaMode::Blend) return false;
            if (m.materialFeatures & MaterialFeatureNprDiffuse)
                return screenRim ||
                       m.nprDiffuse.rimResponse == AssetMaterial::NprDiffuse::RimResponse::ScreenDepth;
            const auto& hair = m.projectedHairRamp;
            return ((m.materialFeatures & MaterialFeatureEyeRadialSurface) && m.eyeSurface.nprLighting) ||
                   ((m.materialFeatures & MaterialFeatureHairProjectedRamp) && hair.lighting.present &&
                    hair.surfaceResponse == AssetMaterial::ProjectedHairRamp::SurfaceResponse::StrandDiffuse);
        };
        for (const std::array<std::uint32_t, 3>& span : snapshot->opaqueSpans) {
            const std::uint32_t meshKey = span[0];
            const std::uint32_t firstInstance = span[1];
            const std::uint32_t instanceCount = span[2];
            const LoadedAsset& spanMesh = sceneMeshes_.at(meshKey);
            if (snapshot->singlePassOpaqueActive &&
                std::none_of(
                    spanMesh.primitives.begin(), spanMesh.primitives.end(),
                    [&](const AssetPrimitive& p) { return drawInMain(spanMesh.materials[p.materialIndex]); })) {
                continue;
            }
            commands.bindVertexBuffer(snapshot->buffers.vertices.at(meshKey), 0);
            commands.bindIndexBuffer(snapshot->buffers.indices.at(meshKey), 0);
            const auto& range = materialTable_.range(meshKey);
            for (const auto& primitive : spanMesh.primitives) {
                const auto& material = spanMesh.materials[primitive.materialIndex];
                if (material.alphaMode == AssetAlphaMode::Blend) continue;
                if (snapshot->singlePassOpaqueActive && !drawInMain(material)) continue;
                replaySurfaceOverlays |= screenRim || materialRim;
                drawPrimitive(commands, spanMesh, primitive, primitive.firstIndex, instanceCount, firstInstance,
                              range.textureBase, range.first, counters, *snapshot, false,
                              mainDepthSplitActive(context));
            }
        }
    }
    if (stage == MainStage::All) recordOrderedStencil(*snapshot, commands, counters, true);
    if (opaque && surfaceOverlays_.enabled() && (!snapshot->singlePassOpaqueActive || replaySurfaceOverlays))
        recordSurfaceOverlays(*snapshot, commands, SceneSurfaceOverlays::Target::Color, counters);
    if (opaque)
        recordOutlineShells(context, *snapshot, commands, snapshot->visibleSpans, OutlineShellPass::Color,
                            counters);
    if (opaque && viewFog_) {
        const auto descriptor =
            bindlessTextures_ ? context.currentFrame : context.currentFrame * totalMaterialCount();
        viewFog_->record(commands, graphics_.view().layout, sceneBindings_.sets()[descriptor], counters);
    }
    if (stage != MainStage::Opaque) {
        for (std::size_t slot = firstTransparent; slot < transparentEnd; ++slot) {
            const scene::SceneInstance* instance = &snapshot->instances.at(snapshot->visibleIndices[slot]);
            const std::uint32_t firstInstance = instance->sourceIndex;
            const std::uint32_t meshKey = instance->meshKey;
            const auto& mesh = sceneMeshes_.at(meshKey);
            const auto& range = materialTable_.range(meshKey);
            commands.bindVertexBuffer(snapshot->buffers.vertices.at(meshKey), 0);
            commands.bindIndexBuffer(snapshot->buffers.indices.at(meshKey), 0);
            std::size_t oitReadIndex = snapshot->transparentOffsets.at(firstInstance);
            for (const auto index : snapshot->buffers.transparentPrimitives.at(meshKey)) {
                const auto* primitive = &mesh.primitives.at(index);
                const auto& material = mesh.materials[primitive->materialIndex];
                if (material.materialStencil.enabled ||
                    (projectedHistoryLayer && !projectedHistoryOverlay(material))) {
                    oitReadIndex += primitive->indexCount;
                    continue;
                }
                if (snapshot->buffers.transparentIndices != VK_NULL_HANDLE) {
                    const VkDeviceSize offsetBytes =
                        static_cast<VkDeviceSize>(oitReadIndex) * sizeof(std::uint32_t);
                    commands.bindIndexBuffer(snapshot->buffers.transparentIndices, offsetBytes);
                }
                drawPrimitive(commands, mesh, *primitive, 0, 1, firstInstance, range.textureBase, range.first,
                              counters, *snapshot, false, false, projectedHistoryLayer);
                oitReadIndex += primitive->indexCount;
            }
        }
    }
    if (stage == MainStage::All) recordOrderedStencil(*snapshot, commands, counters, false);
}

void CharacterSceneRenderer::recordOrderedStencil(const SceneInstanceSnapshot& snapshot,
                                                  rhi::ICommandRecorder& commands,
                                                  SceneSubmissionCounters* counters, bool early) {
    if (graphics_.view().surfaces.ordered.empty()) return;
    struct Draw {
        std::uint16_t queue;
        std::uint32_t instance;
        const AssetPrimitive* primitive;
    };
    std::vector<Draw> draws;
    for (const auto index : snapshot.visibleIndices) {
        const auto& instance = snapshot.instances[index];
        const auto& mesh = sceneMeshes_.at(instance.meshKey);
        for (const auto& primitive : mesh.primitives) {
            const auto& material = mesh.materials[primitive.materialIndex];
            if (material.materialStencil.enabled && (material.materialStencil.queue < 3000) == early)
                draws.push_back({material.materialStencil.queue, index, &primitive});
        }
    }
    std::stable_sort(draws.begin(), draws.end(), [](const auto& a, const auto& b) { return a.queue < b.queue; });
    for (const auto& draw : draws) {
        const auto& instance = snapshot.instances[draw.instance];
        const auto key = instance.meshKey;
        const auto& range = materialTable_.range(key);
        commands.bindVertexBuffer(snapshot.buffers.vertices.at(key), 0);
        commands.bindIndexBuffer(snapshot.buffers.indices.at(key), 0);
        drawPrimitive(commands, sceneMeshes_.at(key), *draw.primitive, draw.primitive->firstIndex, 1,
                      instance.sourceIndex, range.textureBase, range.first, counters, snapshot);
    }
}

void CharacterSceneRenderer::drawPrimitive(rhi::ICommandRecorder& commands, const LoadedAsset& mesh,
                                           const AssetPrimitive& primitive, const std::uint32_t firstIndexOffset,
                                           const std::uint32_t instanceCount, const std::uint32_t firstInstance,
                                           const std::uint32_t textureBase, const std::size_t globalMaterialBase,
                                           SceneSubmissionCounters* counters,
                                           const SceneInstanceSnapshot& snapshot, bool snapshotSurfaceOverlay,
                                           bool allowConservative, bool projectedHistoryLayer) {
    const auto recordRun = [&](const PrimitiveOpacityRun& run) {
        if (run.opacity == 0) return;
        const auto firstInstance = run.firstInstance;
        const auto instanceCount = run.instanceCount;
        const auto frameIndex = snapshot.frameIndex;
        const auto indirectBuffer = snapshot.indirectBuffer;
        const AssetMaterial& material = mesh.materials[primitive.materialIndex];
        if (material.showcasePlatform > 0.5F && !snapshot.settings.characterPresentation.platformEnabled) {
            return;
        }
        const bool blend = material.alphaMode == AssetAlphaMode::Blend;
        const auto& model = snapshot.instances.at(firstInstance).model;
        const auto& gizmo = snapshot.gizmo;
        const bool mirrored = primitiveMirroredTransform(model, gizmo, &primitive - mesh.primitives.data());
        const bool multiplyComposite = (material.materialFeatures & MaterialFeatureMultiplyComposite) != 0;
        const bool vertexColor = material.unlitTextureLayers.useVertexColor && !mesh.vertexColors.empty();
        const bool additive = material.unlitTextureLayers.present &&
                              material.unlitTextureLayers.composite == UnlitTextureLayers::Composite::Additive;
        const auto& transparentPipelines = additive ? (vertexColor ? graphics_.view().surfaces.vertexColorAdditive
                                                                   : graphics_.view().surfaces.additive)
                                                    : (vertexColor ? graphics_.view().surfaces.vertexColorBlend
                                                                   : graphics_.view().surfaces.blend);
        const auto fogPipeline =
            viewFog_ && blend && material.unlitTextureLayers.fogMode == UnlitTextureLayers::FogMode::Scene
                ? viewFog_->materialPipeline(additive, vertexColor,
                                             surfaceFacingIndex(material.doubleSided, mirrored))
                : VK_NULL_HANDLE;
        const auto classPipeline = sampling_.materialClassPipeline(material, mirrored, false, run.opacity);
        const bool surfaceOverlay = opaqueSurfaceOverlay(material);
        const VkPipeline pipeline =
            surfaceOverlay
                ? surfaceOverlays_.pipeline(snapshotSurfaceOverlay ? SceneSurfaceOverlays::Target::Snapshot
                                                                   : SceneSurfaceOverlays::Target::Color,
                                            vertexColor, material.doubleSided, mirrored)
            : fogPipeline ? fogPipeline
            : (material.materialFeatures & MaterialFeatureHairPixelIntegral)
                ? hairIntegralPipeline(material, mirrored, false)
            : multiplyComposite
                ? (graphics_.view().surfaces.multiply[surfaceFacingIndex(material.doubleSided, mirrored)])
            : (material.materialFeatures & MaterialFeatureSceneTint)
                ? graphics_.view().surfaces.tint[mirrored ? 1 : 0]
            : blend ? transparentPipelines[surfaceFacingIndex(material.doubleSided, mirrored)]
            : ordinaryOpaqueMaterial(material)
                ? sampling_.ordinaryOpaquePipeline(material, mirrored, false, run.opacity)
            : classPipeline
                ? classPipeline
                : (graphics_.view().surfaces.opaque[surfaceFacingIndex(material.doubleSided, mirrored)]);
        const auto colorBuffer =
            !snapshot.buffers.vertexColors.empty()
                ? snapshot.buffers.vertexColors.at(snapshot.instances.at(firstInstance).meshKey)
                : meshes_->white();
        commands.bindVertexStream(1, colorBuffer, 0);
        const bool inclusive =
            material.unlitTextureLayers.depthCompare == UnlitTextureLayers::DepthCompare::LessOrEqual;
        const VkPipeline unlitEarly =
            (!projectedHistoryLayer && !surfaceOverlay && !fogPipeline &&
             rasterizationSamples_ == VK_SAMPLE_COUNT_1_BIT && qaIsolationMode_ == 0 && qaEffectMode_ == 0 &&
             earlyUnlitBlendMaterial(material))
                ? graphics_.view().surfaces.unlitEarly[additive][inclusive][vertexColor]
                                                      [surfaceFacingIndex(material.doubleSided, mirrored)]
                : VK_NULL_HANDLE;
        auto fullPipeline =
            projectedHistoryLayer
                ? graphics_.view().surfaces.history[inclusive][vertexColor]
                                                   [surfaceFacingIndex(material.doubleSided, mirrored)]
            : unlitEarly ? unlitEarly
                         : sampling_.materialUvPipeline(
                               material, surfaceOverlay ? pipeline
                                                        : sampling_.materialLightingPipeline(material, pipeline));
        if (material.materialStencil.enabled) {
            const auto stencil = std::find_if(graphics_.view().surfaces.ordered.begin(),
                                              graphics_.view().surfaces.ordered.end(), [&](const auto& entry) {
                                                  return entry.state == material.materialStencil &&
                                                         entry.additive == additive &&
                                                         entry.vertexColor == vertexColor;
                                              });
            if (stencil == graphics_.view().surfaces.ordered.end()) return;
            fullPipeline = stencil->facing[surfaceFacingIndex(material.doubleSided, mirrored)];
        }
        const auto primitiveIndex = static_cast<std::size_t>(&primitive - mesh.primitives.data());
        bool useConservative = allowConservative && run.opacity == 1.F && ordinaryOpaqueMaterial(material) &&
                               firstIndexOffset == primitive.firstIndex &&
                               snapshot.buffers.conservativeIndirect != VK_NULL_HANDLE;
        if (useConservative)
            for (std::uint32_t i = 0; i < instanceCount; ++i) {
                const auto at = snapshot.buffers.conservativeOffsets.at(firstInstance + i) + primitiveIndex;
                if (snapshot.buffers.conservativeSlots.at(at) == UINT32_MAX) {
                    useConservative = false;
                    break;
                }
            }
        const bool selectRadiance = useConservative &&
                                    snapshot.buffers.radianceSelectionIndirect != VK_NULL_HANDLE &&
                                    SceneRadianceSelection::accepts(material);
        commands.bindPipeline(selectRadiance
                                  ? sampling_.radiance()[surfaceFacingIndex(material.doubleSided, mirrored)]
                                  : fullPipeline);
        if (!bindlessTextures_) {
            const std::size_t descriptorIndex =
                frameIndex * totalMaterialCount() + globalMaterialBase + primitive.materialIndex;
            commands.bindDescriptorSet(graphics_.view().layout, sceneBindings_.sets()[descriptorIndex]);
            if (counters != nullptr) {
                ++counters->descriptorSetBinds;
            }
        }
        // BLEND has no mask threshold. Reserve its cutoff word for filtered overlay replay.
        const bool replayOverlay = surfaceOverlay && !snapshotSurfaceOverlay && snapshot.singlePassOpaqueActive;
        const MaterialPushConstants materialConstants{
            blend ? (replayOverlay ? -1.F : 0.F) : material.alphaCutoff,
            static_cast<std::uint32_t>(material.alphaMode),
            material.emissiveStrength,
            material.showcasePlatform,
            material.aoColor,
            material.lamShadowColor,
            material.materialClass == AssetMaterialClass::Hair ? material.hairViewParameters
                                                               : material.matcapColor,
            material.hairParameters,
            material.styleParameters,
            material.featureParameters,
            static_cast<std::uint32_t>(material.materialClass),
            materialFeaturesForFrame(material),
            material.materialProfileVersion,
            static_cast<std::uint32_t>((globalMaterialBase + primitive.materialIndex) << 1U) |
                (!projectedHistoryLayer && snapshot.gizmo.selectedPrimitive ==
                                               static_cast<std::int32_t>(&primitive - mesh.primitives.data())
                     ? 1U
                     : 0U),
        };
        commands.pushConstants(graphics_.view().layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, &materialConstants, sizeof(materialConstants));
        MorphPushConstants morphConstants{};
        morphConstants.nodeOpacity = run.opacity;
        const auto& drawSettings = snapshot.settings;
        morphConstants.weights = drawSettings.morphWeights;
        if (material.outlineSurface.projectSurface)
            morphConstants.weights[1] = drawSettings.antiAliasing == 2 ? 2.F : 1.F;
        if (bindlessTextures_) {
            morphConstants.textureBaseIndex = textureBase + primitive.materialIndex * kMaterialTextureSlots;
        }
        morphConstants.gizmoTransform = primitiveGizmoTransform(gizmo, &primitive - mesh.primitives.data());
        if (surfaceRadiance_ || shadowHistory_) {
            const auto first =
                primitive.firstIndex <= UINT32_MAX && primitive.indexCount <= UINT32_MAX - primitive.firstIndex
                    ? static_cast<std::uint32_t>(primitive.firstIndex)
                    : UINT32_MAX;
            std::memcpy(&morphConstants.weights[0], &first, 4);
        }
        if (opaqueRadianceActive_ && !projectedHistoryLayer && !surfaceOverlay &&
            (opaqueRadianceMaterial(material, run.opacity) ||
             (classPipeline && reusableFabric(material, run.opacity)))) {
            std::memcpy(&morphConstants.weights[0], &firstIndexOffset, 4);
            std::memcpy(&morphConstants.weights[1], &outlineMaskViewExtent_.width, 4);
        }

        commands.pushConstants(graphics_.view().layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               sizeof(MaterialPushConstants), &morphConstants, sizeof(morphConstants));
        std::uint32_t recordedDrawCalls = 0;
        const bool useIndirect = !blend && indirectBuffer != VK_NULL_HANDLE &&
                                 firstIndexOffset == primitive.firstIndex &&
                                 !material.nprDiffuse.rimOrigin.present;
        if (useConservative) {
            const auto& buffers = snapshot.buffers;

            const auto slot = [&](std::uint32_t i) {
                return buffers.conservativeSlots.at(buffers.conservativeOffsets.at(firstInstance + i) +
                                                    primitiveIndex);
            };
            const auto first = slot(0), stride = instanceCount > 1 ? slot(1) - first : 1U;
            bool regular = stride > 0;
            for (std::uint32_t i = 1; regular && i < instanceCount; ++i)
                regular = slot(i) == std::uint64_t(first) + std::uint64_t(i) * stride;
            const auto drawRegion = [&](VkBuffer commandBuffer, VkDeviceSize base) {
                if (regular && buffers.multiDrawIndirect) {
                    for (std::uint32_t i = 0; i < instanceCount;) {
                        const auto count = std::min(buffers.maxDrawIndirectCount, instanceCount - i);
                        commands.drawIndexedIndirect(commandBuffer, base + VkDeviceSize(slot(i)) * 20, count,
                                                     stride * 20);
                        i += count;
                        ++recordedDrawCalls;
                    }
                } else
                    for (std::uint32_t i = 0; i < instanceCount; ++i) {
                        commands.drawIndexedIndirect(commandBuffer, base + VkDeviceSize(slot(i)) * 20, 1, 20);
                        ++recordedDrawCalls;
                    }
            };
            if (selectRadiance) {
                drawRegion(buffers.radianceSelectionIndirect, buffers.radianceFastOffset);
                commands.bindPipeline(fullPipeline);
                if (counters) ++counters->pipelineBinds;
            }
            drawRegion(buffers.conservativeIndirect, 0);
        } else if (useIndirect) {
            if (snapshot.buffers.multiDrawIndirect) {
                for (std::uint32_t i = 0; i < instanceCount;) {
                    const auto count = std::min(snapshot.buffers.maxDrawIndirectCount, instanceCount - i);
                    const auto slot = (snapshot.indirectOffsets).at(firstInstance + i) + primitiveIndex;
                    commands.drawIndexedIndirect(
                        indirectBuffer, slot * sizeof(VkDrawIndexedIndirectCommand), count,
                        static_cast<std::uint32_t>(mesh.primitives.size() *
                                                   sizeof(VkDrawIndexedIndirectCommand)));
                    i += count;
                    ++recordedDrawCalls;
                }
            } else
                for (std::uint32_t i = 0; i < instanceCount; ++i) {
                    const auto slot = (snapshot.indirectOffsets).at(firstInstance + i) + primitiveIndex;
                    commands.drawIndexedIndirect(indirectBuffer, slot * sizeof(VkDrawIndexedIndirectCommand), 1,
                                                 sizeof(VkDrawIndexedIndirectCommand));
                    ++recordedDrawCalls;
                }
        } else {
            const auto drawInstance =
                materialOriginFirstInstance(material, &snapshot, firstInstance, instanceCount);
            if (!projectedHistoryLayer && material.multiplyDepthPrepass) {
                const auto prepass =
                    graphics_.view().surfaces.multiplyDepth[surfaceFacingIndex(material.doubleSided, mirrored)];
                if (prepass != VK_NULL_HANDLE) {
                    commands.bindPipeline(sampling_.materialUvPipeline(
                        material, sampling_.materialLightingPipeline(material, prepass)));
                    commands.drawIndexed(primitive.indexCount, firstIndexOffset, instanceCount, drawInstance);
                    commands.bindPipeline(fullPipeline);
                    ++recordedDrawCalls;
                    if (counters) counters->pipelineBinds += 2;
                }
            }
            commands.drawIndexed(primitive.indexCount, firstIndexOffset, instanceCount, drawInstance);
            ++recordedDrawCalls;
        }
        if (counters != nullptr) {
            counters->drawCalls += recordedDrawCalls;
            if (useIndirect || useConservative) counters->indirectDrawCalls += recordedDrawCalls;
            ++counters->pipelineBinds;
            counters->pushConstantUpdates += 2;
        }
    };
    forEachPrimitiveOpacityRun(snapshot.nodeWorldOpacities, primitive.nodeIndex, firstInstance, instanceCount,
                               recordRun);
}

} // namespace azurerender
