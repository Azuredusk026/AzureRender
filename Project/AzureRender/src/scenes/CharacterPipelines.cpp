#include "scenes/CharacterSceneRenderer.hpp"
#include "scenes/CharacterViewFogFeature.hpp"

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
        std::string message = std::string("Scene graphics group ") + group + " complete: "
            + std::to_string(std::chrono::duration<double, std::milli>(duration).count()) + " ms";
        if (const auto* vulkan = dynamic_cast<const rhi::VulkanRhi*>(&backend_)) {
            const auto usage = vulkan->pipelineCacheUsage();
            message += ", deviceRequests=" + std::to_string(usage.requests)
                + ", deviceHits=" + std::to_string(usage.hits)
                + ", deviceFeedback=" + std::to_string(usage.feedback);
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

void CharacterSceneRenderer::releaseGraphicsPipelines() noexcept {
    staticDraws_.invalidate();
    if (viewFog_) viewFog_->releasePipelines();
    surfaceOverlays_.reset();
    sampling_.reset();
    graphics_.reset();
    localPass_.reset();
}

void CharacterSceneRenderer::createGraphicsPipeline(const RenderContext& context) {
    auto materialContext = context;
    if (localLighting_) {
        auto* backend = dynamic_cast<rhi::VulkanRhi*>(rhi_);
        if (!backend || !context.displayMaskEnabled || context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT)
            throw std::invalid_argument(
                "NPR lighting requires a Vulkan single-sample material view with coverage");
        const auto shader = [&](const char* file) {
            return readBinaryFile(context.shaderDirectory + "/" + file);
        };
        const bool stencil = context.depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
                             context.depthFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
                             context.depthFormat == VK_FORMAT_D16_UNORM_S8_UINT;
        localPass_ = std::make_unique<rhi::VulkanLocalReadPass>(
            *backend,
            rhi::VulkanLocalReadPass::Setup{
                context.sceneColorFormat,
                context.normalFormat,
                context.depthFormat,
                stencil,
                context.localReadEnabled,
                context.maxFramesInFlight,
                context.graphicsQueueFamily,
                shader("fullscreen_triangle.vert.spv"),
                {shader("npr_light.frag.spv"), shader("npr_subpass.frag.spv"), shader("npr_dynamic.frag.spv")}});
        materialContext.sceneRenderPass = localPass_->materialPass();
    }
    graphics_.build(*rhi_, [&](ScenePipelineResources::View& pending) {
        populateGraphicsPipelines(materialContext, pending);
    });
}

// All borrowed data stays within the synchronous registry lifetime. The view
// owns every completed pipeline, including those created before a later error.
struct CharacterSceneRenderer::PipelineBuild {
    const RenderContext& context;
    ScenePipelineRegistry& registry;
    Pipelines::View& output;
    const Description& opaque;
    const Sampling::Sources& sources;
    const SceneSurfaceDemand& demand;
};

void CharacterSceneRenderer::populateGraphicsPipelines(
    const RenderContext& context, Pipelines::View& pending) try {
    PipelineProgress progress(*rhi_);
    Sampling::Sources sources;
    sources.reserve(sceneMeshes_.size());
    SceneSurfaceDemand demand;
    for (const auto& mesh : sceneMeshes_) {
        sources.push_back(&mesh);
        demand.include(mesh);
    }
    if (demand.displayMask && !context.displayMaskEnabled)
        throw std::invalid_argument("displayTransform linear requires a view display-mask attachment");

    rasterizationSamples_ = context.rasterizationSamples;
    const Sampling::Setup setup{
        objectShadowPrepared_, bindlessTextures_, irradianceClipmapActive_, probeFieldActive_, referenceCameraPrepared_,
        bool(opaqueRadiance_), bool(surfaceRadiance_), bool(shadowHistory_), singlePassOpaquePrepared_,
        overlayDepthPass_, radianceSelection_.validationPass(), radianceSelection_.copyPass(),
        snapshotColorAttachmentCount(), kMaxFramesInFlight};
    ScenePipelineRegistry::Preparation preparation(sampling_, context, setup, sources);
    if (sampling_.needsEllipse() && (rasterizationSamples_ != VK_SAMPLE_COUNT_1_BIT ||
        (renderSettings_ && (renderSettings_->antiAliasing == 3 || renderSettings_->antiAliasing == 4))))
        throw std::invalid_argument("coverageTexture ellipse-major requires single-sample spatial rendering");
    if (sampling_.needsUv())
        validateMaterialUvGradientPolicy(MaterialUvGradientPolicy::MirroredCoarseY,
                                         queryMaterialUvGradientSupport(context.physicalDevice));

    referenceProjectedSurface_ = demand.projectedSurface;
    {
        ScenePipelineRegistry registry(*rhi_, sampling_,
            {context.shaderDirectory, bindlessTextures_, objectShadowPrepared_, demand.projectedSurface,
             outlineProjectionEnabled_, computeSkinningEnabled_, irradianceClipmapActive_, probeFieldActive_},
            {context.sceneRenderPass, context.rasterizationSamples, sceneColorAttachmentCount(context),
             context.displayMaskEnabled, context.depthTestEnabled, context.faceCullingEnabled},
            context.preparationWorkers);
        pending.layout = registry.createLayout(sceneBindings_.layout(),
            sizeof(MaterialPushConstants) + sizeof(MorphPushConstants) + sizeof(std::uint32_t));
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
        registry.createTransparency(pending.surfaces, blend, demand, projectedHistoryLayerPass_);
        progress.completed("transparency");
        if (viewFog_)
            viewFog_->initializePipelines(*this, context, blend, bindlessTextures_, computeSkinningEnabled_,
                                          sceneMeshes_);

        blend.cullMode = VK_CULL_MODE_NONE;
        sampling_.initializeHairIntegralPipelines(context, opaque, sources);
        registry.createComposites(pending.surfaces, blend, demand);
        createOutlinePipelines(build, blend);
        createViewPipelines(build, blend);
    }
    progress.completed("remaining");
    Pipelines::validate(pending);
    preparation.complete();
} catch (...) {
    // Dependents retire before the owner rolls back unpublished primaries.
    if (viewFog_) viewFog_->releasePipelines();
    surfaceOverlays_.reset();
    throw;
}

void CharacterSceneRenderer::createOpaquePipelines(const PipelineBuild& build) {
    const char* fragment = objectShadowPrepared_
        ? (bindlessTextures_ ? "/character_snapshot_object_bindless.frag.spv" : "/character_snapshot_object.frag.spv")
        : (bindlessTextures_ ? "/character_snapshot_bindless.frag.spv" : "/character_snapshot.frag.spv");
    const Sampling::Shader shader(sampling_, build.registry.fragmentPath(fragment, true), Sampling::Shader::Kind::Material);
    auto snapshot = build.opaque;
    snapshot.fragmentShader = shader.get();
    snapshot.renderPass = snapshotPass();
    snapshot.colorAttachmentCount = snapshotColorAttachmentCount();
    snapshot.colorWriteMasks.assign(snapshot.colorAttachmentCount, 0);
    std::fill_n(snapshot.colorWriteMasks.begin(), singlePassOpaquePrepared_ ? 5 : 2, 0xf);
    build.registry.createOpaqueAndDepth(build.output.surfaces.opaque, build.opaque, build.output.depth.overlay, snapshot);
    sampling_.initializeMaterialClassPipelines(build.context, build.opaque, snapshot,
        build.registry.meshVertexPath(objectShadowPrepared_ ? "mesh_object" : "mesh"), build.sources);
    surfaceOverlays_.initialize(*rhi_, build.demand.overlays, build.opaque, snapshot);
}

void CharacterSceneRenderer::createSnapshotDepthPipelines(const PipelineBuild& build) {
    const auto path = build.registry.fragmentPath(bindlessTextures_
        ? "/character_snapshot_depth_bindless.frag.spv" : "/character_snapshot_depth.frag.spv");
    const Sampling::Shader fragment(sampling_, path);
    const rhi::ScopedShaderModule vertex(*rhi_, sampling_.readReferenceVertexProgram(
        build.registry.meshVertexPath("character_snapshot_depth")));
    auto desc = build.opaque;
    desc.vertexShader = vertex.get();
    desc.fragmentShader = fragment.get();
    desc.renderPass = snapshotPass();
    desc.colorAttachmentCount = snapshotColorAttachmentCount();
    depthChannel(desc);
    meshOnly(desc);
    auto& depth = build.output.depth;
    if (referencePass_.ready()) {
        const auto support = queryMaterialUvGradientSupport(build.context.physicalDevice);
        const SceneReferenceDepthPass::Programs programs{
            shaderDirectory_, bindlessTextures_, computeSkinningEnabled_, build.context.faceCullingEnabled};
        referencePass_.populateDepth(depth, desc, programs, sampling_, support, false);
        if (referencePass_.targets().visibilityInputs())
            referencePass_.populateDepth(depth, desc, programs, sampling_, support, true);
    }

    for (unsigned facing = 0; facing < depth.snapshotOnly.size(); ++facing) {
        build.registry.setFacing(desc, facing);
        depth.snapshotOnly[facing] = sampling_.createMaterialUvGraphicsPipeline(desc);
        if (sampling_.needsCoverage())
            depth.snapshotCoverage[facing] = sampling_.createCoverageGraphicsPipeline(desc, path);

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
            ordinary[facing] = sampling_.createMaterialUvGraphicsPipeline(pipeline);
            if (rasterizationSamples_ == VK_SAMPLE_COUNT_1_BIT) {
                pipeline.fragmentShader = VK_NULL_HANDLE;
                covered[facing] = sampling_.createMaterialUvGraphicsPipeline(pipeline);
            }
        };
        prefill(desc.renderPass, desc.colorAttachmentCount, depth.snapshotPrefill, depth.snapshotCovered);
        prefill(build.context.sceneRenderPass, sceneColorAttachmentCount(build.context),
                depth.mainPrefill, depth.mainCovered);
    }
}

void CharacterSceneRenderer::createOutlinePipelines(const PipelineBuild& build, const Description& base) {
    auto& outline = build.output.outline;
    {
        const auto path = build.registry.fragmentPath(bindlessTextures_
            ? "/outline_mask_bindless.frag.spv" : "/outline_mask.frag.spv");
        const Sampling::Shader fragment(sampling_, path);
        const Sampling::Shader vertex(sampling_, shaderDirectory_ +
            (computeSkinningEnabled_ ? "/outline_mask_compute.vert.spv" : "/outline_mask.vert.spv"));
        auto mask = base;
        mask.fragmentShader = fragment.get();
        mask.vertexShader = vertex.get();
        mask.renderPass = outlineMaskPass_;
        meshOnly(mask);
        mask.colorAttachmentCount = 1;
        mask.depthTest = mask.depthWrite = mask.alphaBlend = false;
        mask.colorWriteMasks.assign(1, 0xf);
        const std::array targets{&outline.mask, &outline.maskMirrored, &outline.maskDoubleSided};
        for (unsigned facing = 0; facing < targets.size(); ++facing) {
            build.registry.setFacing(mask, facing);
            *targets[facing] = sampling_.createMaterialUvGraphicsPipeline(mask);
            if (sampling_.needsCoverage())
                outline.maskCoverage[facing] = sampling_.createCoverageGraphicsPipeline(mask, path);
        }
    }

    const auto pair = [&](Description& desc, VkPipeline& normal, VkPipeline& mirrored,
                          Pipelines::Pair& coverage, const std::string& path) {
        for (unsigned side = 0; side < 2; ++side) {
            desc.frontFace = side ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
            (side ? mirrored : normal) = sampling_.createMaterialUvGraphicsPipeline(desc);
            if (sampling_.needsCoverage() && outlineProjectionEnabled_)
                coverage[side] = sampling_.createCoverageGraphicsPipeline(desc, path);
        }
    };
    const auto path = build.registry.fragmentPath(bindlessTextures_
        ? "/outline_view_scaled_bindless.frag.spv" : "/outline_view_scaled.frag.spv");
    auto color = build.registry.outline(base);
    pair(color, outline.normal, outline.mirrored, outline.coverage, path);
    if (!outlineProjectionEnabled_) return;
    if (singlePassOpaquePrepared_) {
        // Only a shell that wrote the resolved snapshot depth may accept equality.
        auto resolved = color;
        resolved.depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;
        pair(resolved, outline.resolvedColor[0], outline.resolvedColor[1], outline.resolvedCoverage, path);
    }
    if (referencePass_.ready())
        referencePass_.populateOutline(build.output.depth, color,
            {shaderDirectory_, bindlessTextures_, computeSkinningEnabled_, build.context.faceCullingEnabled});
    const auto depthPath = build.registry.fragmentPath(bindlessTextures_
        ? "/outline_depth_bindless.frag.spv" : "/outline_depth.frag.spv");
    const Sampling::Shader fragment(sampling_, depthPath);
    auto shell = color;
    shell.fragmentShader = fragment.get();
    shell.renderPass = snapshotPass();
    shell.colorAttachmentCount = snapshotColorAttachmentCount();
    shell.depthTest = shell.depthWrite = true;
    shell.depthCompare = VK_COMPARE_OP_LESS;
    depthChannel(shell);
    pair(shell, outline.depth, outline.depthMirrored, outline.depthCoverage, depthPath);
}

void CharacterSceneRenderer::createViewPipelines(const PipelineBuild& build, const Description& base) {
    auto& pending = build.output;
    pending.background = build.registry.createBackground(base);
    // Refraction samples the opaque snapshot, including rays which miss all
    // geometry. Do not write coverage, linear depth or any radiance payload.
    const bool refractive = std::any_of(build.sources.begin(), build.sources.end(), [](const auto* mesh) {
        return std::any_of(mesh->materials.begin(), mesh->materials.end(), [](const auto& material) {
            return (material.materialFeatures & MaterialFeatureSceneRefraction) != 0;
        });
    });
    if (refractive) {
        auto sky = build.opaque;
        sky.renderPass = snapshotPass();
        sky.colorAttachmentCount = snapshotColorAttachmentCount();
        sky.colorWriteMasks.assign(sky.colorAttachmentCount, 0);
        sky.colorWriteMasks[0] = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        pending.snapshotBackground = build.registry.createBackground(sky);
    }
    if (singlePassOpaquePrepared_ && opaqueSsrResolveLayout_) {
        const rhi::PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(std::uint32_t)};
        pending.resolveLayout = rhi_->createPipelineLayout(opaqueSsrResolveLayout_, &push);
        pending.resolve = build.registry.createResolve(pending.resolveLayout);
    }

    const auto shadow = build.registry.createShadows(base, {build.context.shadowRenderPass, false, false});
    pending.shadows.shaded = shadow.shaded;
    pending.shadows.depth = shadow.depth;
    pending.shadows.coverage = shadow.coverage;
    if (objectShadowPrepared_) {
        const auto object = build.registry.createShadows(base,
            {objectShadowAtlas_->renderPass(), true, referenceDemand(build.context).objects});
        pending.shadows.object = object.shaded;
        pending.shadows.objectDepth = object.depth;
        pending.shadows.objectCoverage = object.coverage;
    }
}

} // namespace azurerender
