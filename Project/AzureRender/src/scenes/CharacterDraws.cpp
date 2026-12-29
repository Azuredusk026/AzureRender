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
#include "assets/MaterialRefractionFlow.hpp"
#include "render/IndexedIndirect.hpp"
#include "render/MaterialSampling.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "scene/TransformParity.hpp"
#include "scenes/CharacterRecordingTransform.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace azurerender {
using namespace internal;

std::uint32_t MeshDrawEncoder::materialOriginFirstInstance(const AssetMaterial& material,
                                                           const SceneInstanceSnapshot& snapshot,
                                                           std::uint32_t first, std::uint32_t count) const {
    const auto origin = materialOriginNode(material);
    if (!origin) return first;
    const auto& plan = snapshot.materialOrigins;
    if (!plan) throw std::logic_error("Material origin instance plan is unavailable");
    return plan->firstInstance(*origin, first, count);
}

void MeshDrawEncoder::recordSinglePassOpaqueResolve(const RenderContext& context,
                                                    const SceneInstanceSnapshot& snapshot,
                                                    rhi::ICommandRecorder& commands,
                                                    SceneSubmissionCounters* counters) {
    if (!bindings_.graphics.view().resolve || !surface_.opaqueSsrResolveSets[snapshot.frameIndex]) return;
    commands.bindPipeline(bindings_.graphics.view().resolve);
    commands.bindDescriptorSet(bindings_.graphics.view().resolveLayout,
                               surface_.opaqueSsrResolveSets[snapshot.frameIndex]);
    const std::uint32_t ssrEnabled = snapshot.draw.screenReflection ? 1U : 0U;
    commands.pushConstants(bindings_.graphics.view().resolveLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, &ssrEnabled,
                           sizeof(ssrEnabled));
    commands.draw(3);
    if (counters) {
        ++counters->pipelineBinds;
        ++counters->descriptorSetBinds;
        ++counters->pushConstantUpdates;
        ++counters->drawCalls;
    }
    if (bindings_.bindlessTextures) {
        commands.bindDescriptorSet(bindings_.graphics.view().layout,
                                   bindings_.descriptors.sets()[context.currentFrame]);
        if (counters) ++counters->descriptorSetBinds;
    }
}

void MeshDrawEncoder::recordMainDraws(const RenderContext& context, MainStage stage,
                                      const SceneInstanceSnapshot& snapshot, std::size_t firstTransparent,
                                      std::size_t transparentCount, rhi::ICommandRecorder& commands,
                                      SceneSubmissionCounters* counters, bool projectedHistoryLayer) {
    if (firstTransparent > snapshot.visibleIndices.size()) throw std::out_of_range("Transparent recording range");
    const auto transparentEnd =
        firstTransparent + std::min(transparentCount, snapshot.visibleIndices.size() - firstTransparent);
    commands.setViewport(static_cast<float>(context.renderExtent.width),
                         static_cast<float>(context.renderExtent.height));
    commands.setScissor(context.renderExtent);

    // The global texture array serves every pipeline in this pass, so one
    // bind at the top replaces the per-primitive table switches.
    if (bindings_.bindlessTextures) {
        commands.bindDescriptorSet(bindings_.graphics.view().layout,
                                   bindings_.descriptors.sets()[context.currentFrame]);
        if (counters != nullptr) {
            ++counters->descriptorSetBinds;
        }
    }

    const auto& settings = snapshot.settings;
    const bool opaque = stage != MainStage::Transparent;
    if (opaque && settings.characterPresentation.backgroundEnabled) {
        commands.bindPipeline(bindings_.graphics.view().background);
        if (counters) ++counters->pipelineBinds;
        if (!bindings_.bindlessTextures) {
            const std::size_t backgroundDescriptorIndex = context.currentFrame * inventory_.materials.size();
            commands.bindDescriptorSet(bindings_.graphics.view().layout,
                                       bindings_.descriptors.sets()[backgroundDescriptorIndex]);
            if (counters != nullptr) {
                ++counters->descriptorSetBinds;
            }
        }
        commands.draw(3);
        if (counters) ++counters->drawCalls;
    }
    bool replaySurfaceOverlays = false;
    if (opaque) {
        if (snapshot.singlePassOpaqueActive) {
            recordSinglePassOpaqueResolve(context, snapshot, commands, counters);
        } else if (settings.sceneLightingEnabled && context.depthTestEnabled && !mainDepthSplitActive(context, snapshot.singlePassOpaqueActive))
            recordDepthCoverage(context, snapshot, commands, DepthCoverageMode::MainPrefill, counters);
        const bool ssrComputedForFrame = snapshot.draw.screenReflection;
        const bool screenRim = snapshot.singlePassOpaqueActive && snapshot.draw.screenRim;
        const bool materialRim = snapshot.singlePassOpaqueActive && snapshot.draw.materialRim;
        // The snapshot flags only winning fragments that need scene depth.
        // Resolve leaves those pixels open for the original strict LESS pass.
        const auto drawInMain = [&](const AssetMaterial& m) {
            if (mainOnlyOpaqueMaterial(m, ssrComputedForFrame)) return true;
            if (!(screenRim || materialRim) || m.alphaMode == AssetAlphaMode::Blend) return false;
            if (m.materialFeatures & MaterialFeatureNprDiffuse)
                return screenRim || m.nprDiffuse.rimResponse == AssetMaterial::NprDiffuse::RimResponse::ScreenDepth;
            const auto& hair = m.projectedHairRamp;
            return ((m.materialFeatures & MaterialFeatureEyeRadialSurface) && m.eyeSurface.nprLighting) ||
                   ((m.materialFeatures & MaterialFeatureHairProjectedRamp) && hair.lighting.present &&
                    hair.surfaceResponse == AssetMaterial::ProjectedHairRamp::SurfaceResponse::StrandDiffuse);
        };
        for (const auto& span : snapshot.visibleSpans) {
            const std::uint32_t meshKey = span.meshKey;
            const std::uint32_t firstInstance = span.firstInstance;
            const std::uint32_t instanceCount = span.instanceCount;
            const LoadedAsset& spanMesh = inventory_.meshes.at(meshKey);
            if (snapshot.singlePassOpaqueActive &&
                std::none_of(spanMesh.primitives.begin(), spanMesh.primitives.end(), [&](const AssetPrimitive& p) {
                    return drawInMain(spanMesh.materials[p.materialIndex]);
                })) {
                continue;
            }
            commands.bindVertexBuffer(snapshot.buffers.vertices.at(meshKey), 0);
            commands.bindIndexBuffer(snapshot.buffers.indices.at(meshKey), 0);
            const auto& range = inventory_.materials.range(meshKey);
            for (const auto& primitive : spanMesh.primitives) {
                const auto& material = spanMesh.materials[primitive.materialIndex];
                if (material.alphaMode == AssetAlphaMode::Blend) continue;
                if (snapshot.singlePassOpaqueActive && !drawInMain(material)) continue;
                replaySurfaceOverlays |= screenRim || materialRim;
                drawPrimitive(commands, spanMesh, primitive, primitive.firstIndex, instanceCount, firstInstance,
                              range.textureBase, range.first, counters, snapshot, false,
                              mainDepthSplitActive(context, snapshot.singlePassOpaqueActive));
            }
        }
    }
    if (stage == MainStage::All) recordOrderedStencil(snapshot, commands, counters, true);
    if (opaque && surface_.surfaceOverlays.enabled() && (!snapshot.singlePassOpaqueActive || replaySurfaceOverlays))
        recordSurfaceOverlays(snapshot, commands, SceneSurfaceOverlays::Target::Color, counters);
    if (opaque)
        outlineFeature_.recordOutlineShells(context, snapshot, commands, snapshot.visibleSpans,
                                            OutlineAndPostFeature::OutlineShellPass::Color, counters);
    if (opaque && fog_) {
        const auto descriptor =
            bindings_.bindlessTextures ? context.currentFrame : context.currentFrame * inventory_.materials.size();
        fog_->record(commands, bindings_.graphics.view().layout, bindings_.descriptors.sets()[descriptor],
                     counters);
    }
    if (stage != MainStage::Opaque) {
        for (std::size_t slot = firstTransparent; slot < transparentEnd; ++slot) {
            const scene::SceneInstance* instance = &snapshot.instances.at(snapshot.visibleIndices[slot]);
            const std::uint32_t firstInstance = instance->sourceIndex;
            const std::uint32_t meshKey = instance->meshKey;
            const auto& mesh = inventory_.meshes.at(meshKey);
            const auto& range = inventory_.materials.range(meshKey);
            commands.bindVertexBuffer(snapshot.buffers.vertices.at(meshKey), 0);
            commands.bindIndexBuffer(snapshot.buffers.indices.at(meshKey), 0);
            std::size_t oitReadIndex = snapshot.transparentOffsets.at(firstInstance);
            for (const auto index : snapshot.buffers.transparentPrimitives.at(meshKey)) {
                const auto* primitive = &mesh.primitives.at(index);
                const auto& material = mesh.materials[primitive->materialIndex];
                if (material.materialStencil.enabled ||
                    (projectedHistoryLayer && !projectedHistoryOverlay(material))) {
                    oitReadIndex += primitive->indexCount;
                    continue;
                }
                if (snapshot.buffers.transparentIndices != VK_NULL_HANDLE) {
                    const VkDeviceSize offsetBytes =
                        static_cast<VkDeviceSize>(oitReadIndex) * sizeof(std::uint32_t);
                    commands.bindIndexBuffer(snapshot.buffers.transparentIndices, offsetBytes);
                }
                drawPrimitive(commands, mesh, *primitive, 0, 1, firstInstance, range.textureBase, range.first,
                              counters, snapshot, false, false, projectedHistoryLayer);
                oitReadIndex += primitive->indexCount;
            }
        }
    }
    if (stage == MainStage::All) recordOrderedStencil(snapshot, commands, counters, false);
}

void MeshDrawEncoder::recordOrderedStencil(const SceneInstanceSnapshot& snapshot, rhi::ICommandRecorder& commands,
                                           SceneSubmissionCounters* counters, bool early) {
    if (bindings_.graphics.view().surfaces.ordered.empty()) return;
    struct Draw {
        std::uint16_t queue;
        std::uint32_t instance;
        const AssetPrimitive* primitive;
    };
    std::vector<Draw> draws;
    for (const auto index : snapshot.visibleIndices) {
        const auto& instance = snapshot.instances[index];
        const auto& mesh = inventory_.meshes.at(instance.meshKey);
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
        const auto& range = inventory_.materials.range(key);
        commands.bindVertexBuffer(snapshot.buffers.vertices.at(key), 0);
        commands.bindIndexBuffer(snapshot.buffers.indices.at(key), 0);
        drawPrimitive(commands, inventory_.meshes.at(key), *draw.primitive, draw.primitive->firstIndex, 1,
                      instance.sourceIndex, range.textureBase, range.first, counters, snapshot);
    }
}

void MeshDrawEncoder::drawPrimitive(rhi::ICommandRecorder& commands, const LoadedAsset& mesh,
                                    const AssetPrimitive& primitive, const std::uint32_t firstIndexOffset,
                                    const std::uint32_t instanceCount, const std::uint32_t firstInstance,
                                    const std::uint32_t textureBase, const std::size_t globalMaterialBase,
                                    SceneSubmissionCounters* counters, const SceneInstanceSnapshot& snapshot,
                                    bool snapshotSurfaceOverlay, bool allowConservative,
                                    bool projectedHistoryLayer) {
    const auto recordRun = [&](const PrimitiveOpacityRun& run, float emissionGain) {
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
        const auto facing = surfaceFacingIndex(material.doubleSided, mirrored);
        const auto& surfaces = bindings_.graphics.view().surfaces;
        const auto& layers = material.unlitTextureLayers;
        const bool vertexColor = layers.useVertexColor && !mesh.vertexColors.empty();
        const bool additive = layers.present && layers.composite == UnlitTextureLayers::Composite::Additive;
        const bool inclusive = layers.depthCompare == UnlitTextureLayers::DepthCompare::LessOrEqual;
        const auto classPipeline = bindings_.sampling.materialClassPipeline(material, mirrored, false, run.opacity);
        const bool surfaceOverlay = opaqueSurfaceOverlay(material);
        const auto basePipeline = [&]() -> VkPipeline {
            if (material.materialFeatures & MaterialFeatureHairPixelIntegral)
                return hairIntegralPipeline(material, mirrored, false, snapshot.draw.samples);
            if (material.materialFeatures & MaterialFeatureMultiplyComposite) return surfaces.multiply[facing];
            if (material.materialFeatures & MaterialFeatureSceneTint) return surfaces.tint[mirrored ? 1 : 0];
            if (blend) {
                if (additive) return (vertexColor ? surfaces.vertexColorAdditive : surfaces.additive)[facing];
                return (vertexColor ? surfaces.vertexColorBlend : surfaces.blend)[facing];
            }
            if (ordinaryOpaqueMaterial(material))
                return bindings_.sampling.ordinaryOpaquePipeline(material, mirrored, false, run.opacity);
            return classPipeline ? classPipeline : surfaces.opaque[facing];
        };

        // Apply overrides in binding priority. Stencil and history use complete pipelines.
        const auto selectPipeline = [&]() -> VkPipeline {
            if (material.materialStencil.enabled) {
                for (const auto& entry : surfaces.ordered)
                    if (entry.state == material.materialStencil && entry.additive == additive &&
                        entry.vertexColor == vertexColor)
                        return entry.facing[facing];
                return VK_NULL_HANDLE;
            }
            if (projectedHistoryLayer) return surfaces.history[inclusive][vertexColor][facing];
            if (surfaceOverlay) {
                const auto target = snapshotSurfaceOverlay ? SceneSurfaceOverlays::Target::Snapshot
                                                           : SceneSurfaceOverlays::Target::Color;
                return bindings_.sampling.materialUvPipeline(
                    material,
                    surface_.surfaceOverlays.pipeline(target, vertexColor, material.doubleSided, mirrored));
            }
            VkPipeline fog = VK_NULL_HANDLE;
            if (fog_ && blend && layers.fogMode == UnlitTextureLayers::FogMode::Scene)
                fog = fog_->materialPipeline(additive, vertexColor, facing);
            if (!fog && snapshot.draw.samples == VK_SAMPLE_COUNT_1_BIT && snapshot.draw.isolation == 0 &&
                snapshot.draw.effect == 0 && earlyUnlitBlendMaterial(material)) {
                if (auto early = surfaces.unlitEarly[additive][inclusive][vertexColor][facing]) return early;
            }
            return bindings_.sampling.materialUvPipeline(
                material, bindings_.sampling.materialLightingPipeline(material, fog ? fog : basePipeline()));
        };
        const auto fullPipeline = selectPipeline();
        if (!fullPipeline && material.materialStencil.enabled) return;
        const auto colorBuffer =
            !snapshot.buffers.vertexColors.empty()
                ? snapshot.buffers.vertexColors.at(snapshot.instances.at(firstInstance).meshKey)
                : inventory_.gpu->white();
        commands.bindVertexStream(1, colorBuffer, 0);
        const auto primitiveIndex = static_cast<std::size_t>(&primitive - mesh.primitives.data());
        const auto& buffers = snapshot.buffers;
        const bool useConservative = allowConservative && run.opacity == 1.F && ordinaryOpaqueMaterial(material) &&
                                     firstIndexOffset == primitive.firstIndex && buffers.conservativeIndirect &&
                                     buffers.conservative.complete(firstInstance, instanceCount, primitiveIndex);
        const bool selectRadiance =
            useConservative && buffers.radianceSelectionIndirect && SceneRadianceSelection::accepts(material);
        commands.bindPipeline(selectRadiance ? bindings_.sampling.radiance()[facing] : fullPipeline);
        if (!bindings_.bindlessTextures) {
            const std::size_t descriptorIndex =
                frameIndex * inventory_.materials.size() + globalMaterialBase + primitive.materialIndex;
            commands.bindDescriptorSet(bindings_.graphics.view().layout,
                                       bindings_.descriptors.sets()[descriptorIndex]);
            if (counters != nullptr) {
                ++counters->descriptorSetBinds;
            }
        }
        // BLEND has no mask threshold. Reserve its cutoff word for filtered overlay replay.
        const bool replayOverlay = surfaceOverlay && !snapshotSurfaceOverlay && snapshot.singlePassOpaqueActive;
        auto materialConstants =
            snapshot.draw.material.push(material, globalMaterialBase + primitive.materialIndex);
        materialConstants.emissiveStrength *= emissionGain;
        if (const auto wave = RefractionOscillation::from(material); wave.angularSpeed != 0.F) {
            wave.apply(materialConstants.styleParameters, snapshot.draw.timeSeconds);
        }
        if (blend) materialConstants.alphaCutoff = replayOverlay ? -1.F : 0.F;
        if (!projectedHistoryLayer &&
            snapshot.gizmo.selectedPrimitive == static_cast<std::int32_t>(&primitive - mesh.primitives.data()))
            materialConstants.select();
        commands.pushConstants(bindings_.graphics.view().layout,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, &materialConstants,
                               sizeof(materialConstants));
        mesh::MorphPushConstants morphConstants{};
        morphConstants.nodeOpacity = run.opacity;
        const auto& drawSettings = snapshot.settings;
        morphConstants.weights = drawSettings.morphWeights;
        if (material.outlineSurface.projectSurface)
            morphConstants.weights[1] = drawSettings.antiAliasing == 2 ? 2.F : 1.F;
        if (bindings_.bindlessTextures) {
            morphConstants.textureBaseIndex = textureBase + primitive.materialIndex * mesh::kMaterialTextureSlots;
        }
        morphConstants.gizmoTransform = primitiveGizmoTransform(gizmo, &primitive - mesh.primitives.data());
        if (snapshot.draw.primitiveIds) {
            const auto first =
                primitive.firstIndex <= UINT32_MAX && primitive.indexCount <= UINT32_MAX - primitive.firstIndex
                    ? static_cast<std::uint32_t>(primitive.firstIndex)
                    : UINT32_MAX;
            std::memcpy(&morphConstants.weights[0], &first, 4);
        }
        if (snapshot.draw.opaqueRadiance && !projectedHistoryLayer && !surfaceOverlay &&
            (opaqueRadianceMaterial(material, run.opacity) ||
             (classPipeline && reusableFabric(material, run.opacity)))) {
            std::memcpy(&morphConstants.weights[0], &firstIndexOffset, 4);
            std::memcpy(&morphConstants.weights[1], &snapshot.draw.width, 4);
        }

        commands.pushConstants(bindings_.graphics.view().layout,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               sizeof(MaterialPushConstants), &morphConstants, sizeof(morphConstants));
        std::uint32_t recordedDrawCalls = 0;
        const bool useIndirect = !blend && indirectBuffer != VK_NULL_HANDLE &&
                                 firstIndexOffset == primitive.firstIndex && !materialOriginNode(material);
        const auto limit = buffers.multiDrawIndirect ? buffers.maxDrawIndirectCount : 1U;
        if (useConservative) {
            const auto slot = [&](std::uint32_t i) {
                return buffers.conservative.slot(firstInstance + i, primitiveIndex);
            };
            if (selectRadiance) {
                recordedDrawCalls += recordIndexedIndirect(commands, buffers.radianceSelectionIndirect,
                                                           buffers.radianceFastOffset, instanceCount, limit, slot);
                commands.bindPipeline(fullPipeline);
                if (counters) ++counters->pipelineBinds;
            }
            recordedDrawCalls +=
                recordIndexedIndirect(commands, buffers.conservativeIndirect, 0, instanceCount, limit, slot);
        } else if (useIndirect) {
            const auto slot = [&](std::uint32_t i) {
                return snapshot.indirectOffsets.at(firstInstance + i) + primitiveIndex;
            };
            recordedDrawCalls = recordIndexedIndirect(commands, indirectBuffer, 0, instanceCount, limit, slot);
        } else {
            const auto drawInstance = materialOriginFirstInstance(material, snapshot, firstInstance, instanceCount);
            if (!projectedHistoryLayer && material.multiplyDepthPrepass) {
                const auto prepass = surfaces.multiplyDepth[facing];
                if (prepass != VK_NULL_HANDLE) {
                    commands.bindPipeline(bindings_.sampling.materialUvPipeline(
                        material, bindings_.sampling.materialLightingPipeline(material, prepass)));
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
    snapshot.forEachMaterialRun(primitive.nodeIndex, primitive.materialIndex, firstInstance, instanceCount, true,
                                recordRun);
}

} // namespace azurerender
