#include "render/scene_passes/SceneOutlinePass.hpp"
#include "render/scene_passes/SceneRecordingTransform.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "render/MaterialCutout.hpp"
#include "render/RenderContext.hpp"
#include <algorithm>
#include <stdexcept>

namespace azurerender {
namespace {
struct OutlinePushConstants {
    float samplingScale = 1, reserved = 0;
    std::uint32_t tile = UINT32_MAX;
    float opacity = 1;
    std::array<float, 16> gizmoTransform{};
};
static_assert(sizeof(OutlinePushConstants) == 80);
static_assert(offsetof(OutlinePushConstants, tile) == 8);
static_assert(offsetof(OutlinePushConstants, gizmoTransform) == 16);
} // namespace

void SceneOutlinePass::recordSpan(const View& view, const Bindings& bindings,
                                  const SceneInstanceSnapshot& snapshot, rhi::ICommandRecorder& commands,
                                  const Span& span, Mesh input, SceneSubmissionCounters* counters) {
    const bool depthShell = view.target != Target::Color;
    const bool referenceDepth = view.target == Target::ReferenceDepth;
    const auto& settings = snapshot.settings;
    const auto& mesh = input.asset;
    const auto key = span.meshKey, first = span.firstInstance, count = span.instanceCount;
    const auto eligible = [&](const AssetMaterial& material) {
        if (material.showcasePlatform > .5F || material.materialClass == AssetMaterialClass::Overlay ||
            material.alphaMode == AssetAlphaMode::Blend)
            return false;
        return depthShell ? (material.outlineSurface.present && material.outlineSurface.depthPrepass)
                          : ((material.materialFeatures & MaterialFeatureSilhouetteOutline) != 0 ||
                             (!settings.sceneLightingEnabled && settings.silhouetteOutlineEnabled));
    };
    if (std::none_of(mesh.primitives.begin(), mesh.primitives.end(), [&](const AssetPrimitive& primitive) {
            return eligible(mesh.materials.at(primitive.materialIndex));
        }))
        return;
    if (input.materialBase > bindings.materialCount ||
        mesh.materials.size() > bindings.materialCount - input.materialBase)
        throw std::out_of_range("Invalid outline material range");
    if (!bindings.indexed &&
        (!bindings.materialCount || bindings.slot >= bindings.sets.size() / bindings.materialCount))
        throw std::out_of_range("Invalid outline descriptor slot");
    commands.bindVertexBuffer(snapshot.buffers.vertices.at(key), 0);
    commands.bindIndexBuffer(snapshot.buffers.indices.at(key), 0);
    for (const auto& primitive : mesh.primitives) {
        const auto& material = mesh.materials.at(primitive.materialIndex);
        if (!eligible(material)) continue;
        const auto primitiveIndex = static_cast<std::size_t>(&primitive - mesh.primitives.data());
        const bool mirrored = internal::primitiveMirroredTransform(snapshot.instances.at(first).model,
                                                                   snapshot.gizmo, primitiveIndex);
        if (referenceDepth) {
            const bool respectStencil = view.stencil && material.referenceDepthStencil ==
                                                            AssetMaterial::ReferenceDepthStencil::Respect;
            commands.bindPipeline(bindings.reference[respectStencil ? 1 : 0][mirrored ? 1 : 0]);
        } else {
            const auto& outline = bindings.outline;
            const auto& shell = material.outlineSurface;
            const bool resolved = view.target == Target::Color && view.projection &&
                                  snapshot.singlePassOpaqueActive && shell.present &&
                                  shell.depthPrepass && !shell.maskInstanceInterior;
            const auto side = mirrored ? 1u : 0u;
            VkPipeline pipeline;
            if (material.coverageTexture.present && view.projection)
                pipeline = depthShell ? outline.depthCoverage[side]
                         : resolved ? outline.resolvedCoverage[side] : outline.coverage[side];
            else if (depthShell)
                pipeline = mirrored ? outline.depthMirrored : outline.depth;
            else
                pipeline = resolved ? outline.resolvedColor[side] : (mirrored ? outline.mirrored : outline.normal);
            commands.bindPipeline(bindings.sampling.materialUvPipeline(material, pipeline));
        }
        if (counters) ++counters->pipelineBinds;
        const auto identity = static_cast<std::uint32_t>(input.materialBase + primitive.materialIndex);
        const auto firstTexture = static_cast<std::uint32_t>(
            input.textureBase + primitive.materialIndex * SceneMaterialTable::materialSlots);
        if (!bindings.indexed) {
            bindings.frame.bind(commands, bindings.layout,
                                       bindings.sets.at(bindings.slot * bindings.materialCount + identity));
            if (counters) ++counters->descriptorSetBinds;
        }
        if (view.projection) {
            struct CoveragePush {
                float cutoff;
                std::uint32_t mode, features;
            };
            const auto cutout = MaterialCutout::of(material);
            const CoveragePush coverage{cutout.parameter, cutout.mode, view.material.features(material)};
            const auto coverageBytes = static_cast<std::uint32_t>(
                referenceDepth ? offsetof(CoveragePush, features) : sizeof(coverage));
            commands.pushConstants(bindings.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                   0, &coverage, coverageBytes);
            if (referenceDepth)
                commands.pushConstants(bindings.layout,
                                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                       featuresOffset, &coverage.features, sizeof(coverage.features));
            const std::array<std::uint32_t, 2> indices{firstTexture, identity};
            commands.pushConstants(bindings.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                   120, indices.data(), sizeof(indices));
            if (counters) counters->pushConstantUpdates += referenceDepth ? 3 : 2;
        }
        OutlinePushConstants morph{};
        morph.samplingScale = settings.antiAliasing == 2 ? 2.F : 1.F;
        morph.gizmoTransform = internal::primitiveGizmoTransform(snapshot.gizmo, primitiveIndex);
        commands.pushConstants(bindings.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               materialBytes, &morph, sizeof(morph));
        if (counters) ++counters->pushConstantUpdates;
        const bool maskInterior = !depthShell && material.outlineSurface.maskInstanceInterior;
        forEachPrimitiveOpacityRun(
            snapshot.nodeWorldOpacities, primitive.nodeIndex, first, count,
            [&](const PrimitiveOpacityRun& run) {
                if (run.opacity == 0) return;
                for (std::uint32_t index = 0; index < run.instanceCount;) {
                    const auto source = run.firstInstance + index;
                    const auto tile =
                        maskInterior ? snapshot.buffers.outlineMaskTiles.at(source) : UINT32_MAX;
                    std::uint32_t batch = 1;
                    if (!maskInterior)
                        batch = run.instanceCount - index;
                    else if (tile == UINT32_MAX)
                        while (index + batch < run.instanceCount &&
                               snapshot.buffers.outlineMaskTiles.at(source + batch) == tile)
                            ++batch;
                    struct MaskPush {
                        std::uint32_t tile;
                        float opacity;
                    };
                    const MaskPush coverage{referenceDepth ? firstTexture : tile, run.opacity};
                    commands.pushConstants(
                        bindings.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                        materialBytes + offsetof(OutlinePushConstants, tile), &coverage, sizeof(coverage));
                    commands.drawIndexed(primitive.indexCount, primitive.firstIndex, batch, source);
                    if (counters) {
                        ++counters->drawCalls;
                        ++counters->pushConstantUpdates;
                    }
                    index += batch;
                }
            });
    }
}
} // namespace azurerender
