#include "scenes/mesh/DepthOnlyFeature.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "scenes/mesh/MeshDrawEncoder.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/scene_passes/ScenePipelineRegistry.hpp"

namespace azurerender {
void DepthOnlyFeature::attach(const RenderContext& context) {
    using Sampling = SceneMaterialSampling;
    view_.rasterizationSamples = context.rasterizationSamples;
    Sampling::Sources sources;
    for (const auto& asset : inventory_.meshes)
        sources.push_back(&asset);
    Sampling::Setup setup{};
    setup.bindless = bindings_.bindlessTextures;
    setup.referenceCamera = surface_.referenceCameraPrepared;
    setup.frameCount = mesh::kMaxFramesInFlight;
    ScenePipelineRegistry::Preparation preparation(bindings_.sampling, context, setup, sources);
    bindings_.graphics.build(*device_.rhi, [&](ScenePipelineResources::View& pipelines) {
        const rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                              sizeof(MaterialPushConstants) + sizeof(mesh::MorphPushConstants) +
                                                  sizeof(std::uint32_t)};
        const auto layouts = bindings_.layouts();
        pipelines.layout = device_.rhi->createPipelineLayoutForSets(layouts.data(), static_cast<unsigned>(layouts.size()), &push);
        const auto vertexName = bindings_.shaderDirectory + (bindings_.computeSkinningEnabled
                                                                 ? "/character_snapshot_depth_compute.vert.spv"
                                                                 : "/character_snapshot_depth.vert.spv");
        const auto fragmentName =
            bindings_.shaderDirectory +
            sceneFragmentVariant(bindings_.bindlessTextures ? "/character_snapshot_depth_bindless.frag.spv"
                                                            : "/character_snapshot_depth.frag.spv",
                                 context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT, false);
        const rhi::ScopedShaderModule vertex(*device_.rhi,
                                             bindings_.sampling.readReferenceVertexProgram(vertexName));
        const Sampling::Shader fragment(bindings_.sampling, fragmentName);
        auto desc = ScenePipelineRegistry::meshRaster(
            {context.sceneRenderPass, context.rasterizationSamples, sceneColorAttachmentCount(context),
             context.displayMaskEnabled, true, context.faceCullingEnabled},
            pipelines.layout, vertex.get(), fragment.get());
        desc.vertexAttributes.pop_back();
        desc.vertexBindings.resize(1);
        desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0);
        // A sampled depth image needs the actual surface, including cutout coverage.
        desc.depthBias = false;
        auto& depth = pipelines.depth;
        for (unsigned facing = 0; facing < depth.snapshotOnly.size(); ++facing) {
            ScenePipelineRegistry::setFacing(desc, facing, context.faceCullingEnabled);
            depth.snapshotOnly[facing] = bindings_.sampling.createMaterialUvGraphicsPipeline(desc);
            if (bindings_.sampling.needsCoverage())
                depth.snapshotCoverage[facing] =
                    bindings_.sampling.createCoverageGraphicsPipeline(desc, fragmentName);
        }
    });
    preparation.complete();
}

void DepthOnlyFeature::resize(const RenderContext& context) {
    detach(context);
    attach(context);
}

void DepthOnlyFeature::detach(const RenderContext&) noexcept {
    frame_.reset();
    bindings_.sampling.reset();
    bindings_.graphics.reset();
}

void DepthOnlyFeature::prepare(const SceneFrameData& frame) {
    frame_.reset();
    if (!geometry_.snapshot || geometry_.snapshot->frameIndex != frame.currentFrame)
        throw std::logic_error("Depth output requires the current geometry");
    frame_ = geometry_.snapshot;
}

void DepthOnlyFeature::declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                                     const RenderContext& context, RenderGraphBlackboard& board) {
    const auto& geometry = board.require(characterGeometry);
    if (geometry.instances != frame_ || !frame_ || context.currentFrame != frame_->frameIndex)
        throw std::logic_error("Depth output cannot mix frame slots");
    auto pass = graph.addGraphicsPass(
        "mesh-depth-only", draws_.mainPassDescription(*geometry.context, false),
        [this, view = geometry.context, frame = frame_](rhi::ICommandRecorder& commands) {
            if (auto* counters = view->submissionCounters) {
                counters->instances += frame->instances.size();
                counters->visibleInstances += frame->visibleIndices.size();
            }
            draws_.recordDepthCoverage(*view, *frame, commands, MeshDrawEncoder::DepthCoverageMode::OutputDepth,
                                       view->submissionCounters);
        });
    geometry.use(graph, pass, true);
    // The shared scene framebuffer also clears its other attachments on begin.
    declareSceneAttachments(graph, pass, resources);
}
} // namespace azurerender
