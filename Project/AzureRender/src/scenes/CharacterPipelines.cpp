#include "scenes/mesh/MeshPrograms.hpp"
#include "render/MorphGpuData.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
#include "render/MaterialPipelinePolicy.hpp"

#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/MaterialUvGradients.hpp"
#include "render/RenderSettings.hpp"
#include "render/scene_passes/ScenePipelineRegistry.hpp"
#include "render/scene_passes/SceneSurfaceDemand.hpp"
#include "rhi/ScopedShaderModule.hpp"
#include "rhi/VulkanRhi.hpp"
#include "resources/BinaryFile.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using Description = rhi::GraphicsPipelineDesc;
using Sampling = SceneMaterialSampling;
using Pipelines = ScenePipelineResources;

class PipelineProgress final {
public:
    explicit PipelineProgress(const rhi::IRhi& backend) : backend_(backend) {}

    void completed(const char* group) {
        const auto now = std::chrono::steady_clock::now();
        const auto duration = now - std::exchange(previous_, now);
        if (duration < std::chrono::seconds(1)) return;
        std::string message = std::string("Scene graphics group ") + group + " complete: " +
                              std::to_string(std::chrono::duration<double, std::milli>(duration).count()) + " ms";
        if (const auto* vulkan = dynamic_cast<const rhi::VulkanRhi*>(&backend_)) {
            const auto usage = vulkan->pipelineCacheUsage();
            message += ", deviceRequests=" + std::to_string(usage.requests) +
                       ", deviceHits=" + std::to_string(usage.hits) +
                       ", deviceFeedback=" + std::to_string(usage.feedback);
        }
        RuntimeDiagnostics::instance().info("render", std::move(message));
    }

private:
    const rhi::IRhi& backend_;
    std::chrono::steady_clock::time_point previous_ = std::chrono::steady_clock::now();
};

bool stencilSupported(const RenderContext& context) {
    const auto& pass = context.scenePassDescription;
    return pass && pass->depthAttachment >= 0 && pass->attachments.at(pass->depthAttachment).clearStencil;
}

void meshOnly(Description& desc) {
    desc.vertexAttributes.pop_back();
    desc.vertexBindings.resize(1);
}

void depthChannel(Description& desc) {
    desc.colorWriteMasks.assign(desc.colorAttachmentCount, 0);
    desc.colorWriteMasks[1] = VK_COLOR_COMPONENT_R_BIT;
}

} // namespace

void mesh::MeshPrograms::releaseGraphicsPipelines() noexcept {
    data_.surface.staticDraws.invalidate();
    if (data_.lighting.fog) data_.lighting.fog->releasePipelines();
    data_.surface.surfaceOverlays.reset();
    data_.bindings.sampling.reset();
    data_.bindings.graphics.reset();
    if (data_.view.features.outline) features_.outline.releaseLocalPass();
}

void mesh::MeshPrograms::createGraphicsPipeline(const RenderContext& context) {
    if (data_.view.features.depthOnly) {
        features_.depth.attach(context);
        return;
    }
    auto materialContext = context;
    if (localLighting_ && data_.view.features.outline)
        materialContext.sceneRenderPass = features_.outline.createLocalPass(context);
    data_.bindings.graphics.build(*data_.device.rhi, [&](ScenePipelineResources::View& pending) {
        populateGraphicsPipelines(materialContext, pending);
    });
}

// All borrowed data stays within the synchronous registry lifetime. The view
// owns every completed pipeline, including those created before a later error.
struct mesh::MeshPrograms::PipelineBuild {
    const RenderContext& context;
    ScenePipelineRegistry& registry;
    Pipelines::View& output;
    const Description& opaque;
    const Sampling::Sources& sources;
    const SceneSurfaceDemand& demand;
};

void mesh::MeshPrograms::populateGraphicsPipelines(const RenderContext& context, Pipelines::View& pending) try {
    PipelineProgress progress(*data_.device.rhi);
    Sampling::Sources sources;
    sources.reserve(data_.inventory.meshes.size());
    SceneSurfaceDemand demand;
    for (const auto& mesh : data_.inventory.meshes) {
        sources.push_back(&mesh);
        demand.include(mesh);
    }
    if (demand.displayMask && !context.displayMaskEnabled)
        throw std::invalid_argument("displayTransform linear requires a view display-mask attachment");

    data_.view.rasterizationSamples = context.rasterizationSamples;
    const Sampling::Setup setup{data_.shadows.objectShadowPrepared,
                                data_.bindings.bindlessTextures,
                                data_.lighting.irradianceClipmapActive,
                                data_.bindings.probeFieldActive,
                                data_.surface.referenceCameraPrepared,
                                bool(data_.surface.opaqueRadiance),
                                bool(data_.surface.surfaceRadiance),
                                bool(data_.shadows.history),
                                data_.surface.singlePassOpaquePrepared,
                                data_.surface.overlayDepthPass,
                                data_.surface.radianceSelection.validationPass(),
                                data_.surface.radianceSelection.copyPass(),
                                data_.surface.snapshotColorAttachmentCount(),
                                mesh::kMaxFramesInFlight};
    ScenePipelineRegistry::Preparation preparation(data_.bindings.sampling, context, setup, sources);
    if (data_.bindings.sampling.needsEllipse() &&
        (data_.view.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT ||
         (data_.view.settings &&
          (data_.view.settings->antiAliasing == 3 || data_.view.settings->antiAliasing == 4))))
        throw std::invalid_argument("coverageTexture ellipse-major requires single-sample spatial rendering");
    if (data_.bindings.sampling.needsUv())
        validateMaterialUvGradientPolicy(MaterialUvGradientPolicy::MirroredCoarseY,
                                         queryMaterialUvGradientSupport(context.physicalDevice));

    demand.projectedSurface &= data_.view.features.outline;
    data_.surface.referenceProjectedSurface = demand.projectedSurface;
    {
        ScenePipelineRegistry registry(
            *data_.device.rhi, data_.bindings.sampling,
            {context.shaderDirectory, data_.bindings.bindlessTextures, data_.shadows.objectShadowPrepared,
             demand.projectedSurface, data_.outline.projectionEnabled, data_.bindings.computeSkinningEnabled,
             data_.lighting.irradianceClipmapActive, data_.bindings.probeFieldActive},
            {context.sceneRenderPass, context.rasterizationSamples, sceneColorAttachmentCount(context),
             context.displayMaskEnabled, context.depthTestEnabled, context.faceCullingEnabled},
            context.preparationWorkers);
        pending.layout = registry.createLayout(data_.bindings.layouts(),
                                               sizeof(MaterialPushConstants) + sizeof(mesh::MorphPushConstants) +
                                                   sizeof(std::uint32_t));
        const auto opaque = registry.material(pending.layout);
        const PipelineBuild build{context, registry, pending, opaque, sources, demand};
        createOpaquePipelines(build);
        progress.completed("materialClasses");
        createSnapshotDepthPipelines(build);

        auto blend = opaque;
        blend.cullMode = context.faceCullingEnabled ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
        blend.alphaBlend = true;
        blend.depthWrite = false;
        registry.createStencil(pending.surfaces, blend, demand, stencilSupported(context));
        progress.completed("depthAndStencil");
        registry.createTransparency(pending.surfaces, blend, demand, data_.reflection.projectedHistoryLayerPass);
        progress.completed("transparency");
        if (data_.lighting.fog)
            data_.lighting.fog->initializePipelines(data_.bindings.sampling, context, blend,
                                                    data_.bindings.bindlessTextures,
                                                    data_.bindings.computeSkinningEnabled, data_.inventory.meshes);

        blend.cullMode = VK_CULL_MODE_NONE;
        data_.bindings.sampling.initializeHairIntegralPipelines(context, opaque, sources);
        registry.createComposites(pending.surfaces, blend, demand);
        if (data_.view.features.outline) createOutlinePipelines(build, blend);
        createViewPipelines(build, blend);
    }
    progress.completed("remaining");
    Pipelines::validate(pending);
    preparation.complete();
} catch (...) {
    // Dependents retire before the owner rolls back unpublished primaries.
    if (data_.lighting.fog) data_.lighting.fog->releasePipelines();
    data_.surface.surfaceOverlays.reset();
    throw;
}

void mesh::MeshPrograms::createOpaquePipelines(const PipelineBuild& build) {
    const char* fragment = data_.shadows.objectShadowPrepared
                               ? (data_.bindings.bindlessTextures ? "/character_snapshot_object_bindless.frag.spv"
                                                                  : "/character_snapshot_object.frag.spv")
                               : (data_.bindings.bindlessTextures ? "/character_snapshot_bindless.frag.spv"
                                                                  : "/character_snapshot.frag.spv");
    const Sampling::Shader shader(data_.bindings.sampling, build.registry.fragmentPath(fragment, true),
                                  Sampling::Shader::Kind::Material);
    auto snapshot = build.opaque;
    snapshot.fragmentShader = shader.get();
    snapshot.renderPass = data_.surface.snapshotPass();
    snapshot.colorAttachmentCount = data_.surface.snapshotColorAttachmentCount();
    snapshot.colorWriteMasks.assign(snapshot.colorAttachmentCount, 0);
    std::fill_n(snapshot.colorWriteMasks.begin(), data_.surface.singlePassOpaquePrepared ? 5 : 2, 0xf);
    build.registry.createOpaqueAndDepth(build.output.surfaces.opaque, build.opaque, build.output.depth.overlay,
                                        snapshot);
    data_.bindings.sampling.initializeMaterialClassPipelines(
        build.context, build.opaque, snapshot,
        build.registry.meshVertexPath(data_.shadows.objectShadowPrepared ? "mesh_object" : "mesh"), build.sources);
    data_.surface.surfaceOverlays.initialize(*data_.device.rhi, build.demand.overlays, build.opaque, snapshot);
}

void mesh::MeshPrograms::createSnapshotDepthPipelines(const PipelineBuild& build) {
    const auto path =
        build.registry.fragmentPath(data_.bindings.bindlessTextures ? "/character_snapshot_depth_bindless.frag.spv"
                                                                    : "/character_snapshot_depth.frag.spv");
    const Sampling::Shader fragment(data_.bindings.sampling, path);
    const rhi::ScopedShaderModule vertex(*data_.device.rhi,
                                         data_.bindings.sampling.readReferenceVertexProgram(
                                             build.registry.meshVertexPath("character_snapshot_depth")));
    auto desc = build.opaque;
    desc.vertexShader = vertex.get();
    desc.fragmentShader = fragment.get();
    desc.renderPass = data_.surface.snapshotPass();
    desc.colorAttachmentCount = data_.surface.snapshotColorAttachmentCount();
    depthChannel(desc);
    meshOnly(desc);
    auto& depth = build.output.depth;
    if (data_.surface.referencePass.ready()) {
        const auto support = queryMaterialUvGradientSupport(build.context.physicalDevice);
        const SceneReferenceDepthPass::Programs programs{
            data_.bindings.shaderDirectory, data_.bindings.bindlessTextures, data_.bindings.computeSkinningEnabled,
            build.context.faceCullingEnabled};
        data_.surface.referencePass.populateDepth(depth, desc, programs, data_.bindings.sampling, support, false);
        if (data_.surface.referencePass.targets().visibilityInputs())
            data_.surface.referencePass.populateDepth(depth, desc, programs, data_.bindings.sampling, support,
                                                      true);
    }

    for (unsigned facing = 0; facing < depth.snapshotOnly.size(); ++facing) {
        build.registry.setFacing(desc, facing);
        depth.snapshotOnly[facing] = data_.bindings.sampling.createMaterialUvGraphicsPipeline(desc);
        if (data_.bindings.sampling.needsCoverage())
            depth.snapshotCoverage[facing] = data_.bindings.sampling.createCoverageGraphicsPipeline(desc, path);

        // Only prefill is biased. Strict LESS preserves coplanar color draw order.
        const auto prefill = [&](VkRenderPass pass, unsigned colors, Pipelines::Culling& ordinary,
                                 Pipelines::Culling& covered) {
            auto pipeline = desc;
            pipeline.renderPass = pass;
            pipeline.colorAttachmentCount = colors;
            pipeline.colorWriteMasks.assign(colors, 0);
            pipeline.depthBias = true;
            pipeline.depthBiasConstant = 1.F;
            pipeline.depthBiasSlope = 0.F;
            ordinary[facing] = data_.bindings.sampling.createMaterialUvGraphicsPipeline(pipeline);
            if (data_.view.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT) {
                pipeline.fragmentShader = VK_NULL_HANDLE;
                covered[facing] = data_.bindings.sampling.createMaterialUvGraphicsPipeline(pipeline);
            }
        };
        prefill(desc.renderPass, desc.colorAttachmentCount, depth.snapshotPrefill, depth.snapshotCovered);
        prefill(build.context.sceneRenderPass, sceneColorAttachmentCount(build.context), depth.mainPrefill,
                depth.mainCovered);
    }
}

void mesh::MeshPrograms::createOutlinePipelines(const PipelineBuild& build, const Description& base) {
    auto& outline = build.output.outline;
    {
        const auto path = build.registry.fragmentPath(
            data_.bindings.bindlessTextures ? "/outline_mask_bindless.frag.spv" : "/outline_mask.frag.spv");
        const Sampling::Shader fragment(data_.bindings.sampling, path);
        const Sampling::Shader vertex(data_.bindings.sampling,
                                      data_.bindings.shaderDirectory + (data_.bindings.computeSkinningEnabled
                                                                            ? "/outline_mask_compute.vert.spv"
                                                                            : "/outline_mask.vert.spv"));
        auto mask = base;
        mask.fragmentShader = fragment.get();
        mask.vertexShader = vertex.get();
        mask.renderPass = data_.outline.maskPass;
        meshOnly(mask);
        mask.colorAttachmentCount = 1;
        mask.depthTest = mask.depthWrite = mask.alphaBlend = false;
        mask.colorWriteMasks.assign(1, 0xf);
        const std::array targets{&outline.mask, &outline.maskMirrored, &outline.maskDoubleSided};
        for (unsigned facing = 0; facing < targets.size(); ++facing) {
            build.registry.setFacing(mask, facing);
            *targets[facing] = data_.bindings.sampling.createMaterialUvGraphicsPipeline(mask);
            if (data_.bindings.sampling.needsCoverage())
                outline.maskCoverage[facing] = data_.bindings.sampling.createCoverageGraphicsPipeline(mask, path);
        }
    }

    const auto pair = [&](Description& desc, VkPipeline& normal, VkPipeline& mirrored, Pipelines::Pair& coverage,
                          const std::string& path) {
        for (unsigned side = 0; side < 2; ++side) {
            desc.frontFace = side ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
            (side ? mirrored : normal) = data_.bindings.sampling.createMaterialUvGraphicsPipeline(desc);
            if (data_.bindings.sampling.needsCoverage() && data_.outline.projectionEnabled)
                coverage[side] = data_.bindings.sampling.createCoverageGraphicsPipeline(desc, path);
        }
    };
    const auto path =
        build.registry.fragmentPath(data_.bindings.bindlessTextures ? "/outline_view_scaled_bindless.frag.spv"
                                                                    : "/outline_view_scaled.frag.spv");
    auto color = build.registry.outline(base);
    pair(color, outline.normal, outline.mirrored, outline.coverage, path);
    if (!data_.outline.projectionEnabled) return;
    if (data_.surface.singlePassOpaquePrepared) {
        // Only a shell that wrote the resolved snapshot depth may accept equality.
        auto resolved = color;
        resolved.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
        pair(resolved, outline.resolvedColor[0], outline.resolvedColor[1], outline.resolvedCoverage, path);
    }
    if (data_.surface.referencePass.ready())
        data_.surface.referencePass.populateOutline(
            build.output.depth, color,
            {data_.bindings.shaderDirectory, data_.bindings.bindlessTextures, data_.bindings.computeSkinningEnabled,
             build.context.faceCullingEnabled});
    const auto depthPath = build.registry.fragmentPath(
        data_.bindings.bindlessTextures ? "/outline_depth_bindless.frag.spv" : "/outline_depth.frag.spv");
    const Sampling::Shader fragment(data_.bindings.sampling, depthPath);
    auto shell = color;
    shell.fragmentShader = fragment.get();
    shell.renderPass = data_.surface.snapshotPass();
    shell.colorAttachmentCount = data_.surface.snapshotColorAttachmentCount();
    shell.depthTest = shell.depthWrite = true;
    shell.depthCompare = VK_COMPARE_OP_LESS;
    depthChannel(shell);
    pair(shell, outline.depth, outline.depthMirrored, outline.depthCoverage, depthPath);
}

void mesh::MeshPrograms::createViewPipelines(const PipelineBuild& build, const Description& base) {
    auto& pending = build.output;
    pending.background = build.registry.createBackground(base);
    const auto* material = data_.bindings.sky.get();
    if (material) pending.materialSky = build.registry.createBackground(base, material->layout());
    // Refraction samples the opaque snapshot, including rays which miss all
    // geometry. Do not write coverage, linear depth or any radiance payload.
    const bool refractive = std::any_of(build.sources.begin(), build.sources.end(), [](const auto* mesh) {
        return std::any_of(mesh->materials.begin(), mesh->materials.end(), [](const auto& material) {
            return (material.materialFeatures & MaterialFeatureSceneRefraction) != 0;
        });
    });
    if (refractive) {
        auto sky = build.opaque;
        sky.renderPass = data_.surface.snapshotPass();
        sky.colorAttachmentCount = data_.surface.snapshotColorAttachmentCount();
        sky.colorWriteMasks.assign(sky.colorAttachmentCount, 0);
        sky.colorWriteMasks[0] = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        pending.snapshotBackground = build.registry.createBackground(sky);
        if (material) pending.snapshotSky = build.registry.createBackground(sky, material->layout());
    }
    if (data_.surface.singlePassOpaquePrepared && data_.surface.opaqueSsrResolveLayout) {
        const rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(std::uint32_t)};
        pending.resolveLayout = data_.device.rhi->createPipelineLayout(data_.surface.opaqueSsrResolveLayout, &push);
        pending.resolve = build.registry.createResolve(pending.resolveLayout);
    }

    if (!data_.view.features.shadows) return;
    const auto shadow = build.registry.createShadows(base, {build.context.shadowRenderPass, false, false});
    pending.shadows.shaded = shadow.shaded;
    pending.shadows.depth = shadow.depth;
    pending.shadows.coverage = shadow.coverage;
    if (data_.shadows.objectShadowPrepared) {
        const auto object =
            build.registry.createShadows(base, {data_.shadows.objectAtlas->renderPass(), true,
                                                mesh::SurfaceResources::referenceDemand(build.context).objects});
        pending.shadows.object = object.shaded;
        pending.shadows.objectDepth = object.depth;
        pending.shadows.objectCoverage = object.coverage;
    }
}

} // namespace azurerender
