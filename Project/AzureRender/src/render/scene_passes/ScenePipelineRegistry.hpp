#pragma once
#include "render/scene_passes/SceneFrameSets.hpp"

#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/scene_passes/ScenePipelineResources.hpp"
#include "rhi/ScopedShaderModule.hpp"

#include <array>
#include <string>

namespace azurerender {
class RecordingWorkerPool;
struct SceneSurfaceDemand;

// A synchronous creation batch. The caller owns completed pipelines and layouts.
// Sampling owns its specialization caches and must outlive the batch.
class ScenePipelineRegistry final {
public:
    using Description = rhi::GraphicsPipelineDesc;
    using Facing = ScenePipelineResources::Facing;
    using Surfaces = ScenePipelineResources::Surfaces;
    // One fresh sampling epoch per scene build. Roll back after temporary modules
    // have retired, including all keyed derivatives of unpublished pipelines.
    class Preparation final {
    public:
        Preparation(SceneMaterialSampling& sampling, const RenderContext& context,
                    const SceneMaterialSampling::Setup& setup, const SceneMaterialSampling::Sources& sources)
            : sampling_(sampling) { sampling_.prepare(context, setup, sources); }
        Preparation(const Preparation&) = delete;
        Preparation& operator=(const Preparation&) = delete;
        ~Preparation() { if (!complete_) sampling_.reset(); }
        void complete() noexcept { complete_ = true; }
    private:
        SceneMaterialSampling& sampling_;
        bool complete_{};
    };

    struct Programs {
        std::string directory;
        bool indexed, objectShadows, projectedSurface, outlineProjection, computeSkinning;
        bool clipmap, probeField;
    };
    struct Raster {
        VkRenderPass scene;
        VkSampleCountFlagBits samples;
        unsigned attachments;
        bool displayMask, depthTest, faceCulling;
    };
    struct ShadowPass {
        VkRenderPass pass;
        bool object, referenceVisibility;
    };
    struct ShadowPipelines {
        VkPipeline shaded{}, depth{}, coverage{};
    };

    ScenePipelineRegistry(rhi::IRhi&, SceneMaterialSampling&, Programs, Raster, RecordingWorkerPool*);
    ScenePipelineRegistry(const ScenePipelineRegistry&) = delete;
    ScenePipelineRegistry& operator=(const ScenePipelineRegistry&) = delete;

    std::string meshVertexPath(std::string name) const;
    std::string fragmentPath(std::string file, bool material = false) const;
    const std::string& materialFragmentPath() const noexcept { return materialPath_; }
    VkPipelineLayout createLayout(const SceneSetLayouts&, unsigned pushBytes) const;
    static Description meshRaster(const Raster&, VkPipelineLayout, VkShaderModule vertex, VkShaderModule fragment);
    Description material(VkPipelineLayout) const;
    Description outline(const Description&) const;
    static void setFacing(Description&, unsigned facing, bool faceCulling);
    void setFacing(Description& desc, unsigned facing) const { setFacing(desc, facing, raster_.faceCulling); }
    void createFacing(Facing&, const Description&) const;
    void createOpaqueAndDepth(Facing&, const Description&, Facing&, const Description&) const;
    void createStencil(Surfaces&, const Description&, const SceneSurfaceDemand&, bool supported) const;
    void createTransparency(Surfaces&, const Description&, const SceneSurfaceDemand&, VkRenderPass history) const;
    void createComposites(Surfaces&, const Description&, const SceneSurfaceDemand&) const;
    VkPipeline createBackground(const Description&, VkPipelineLayout skyLayout = VK_NULL_HANDLE) const;
    VkPipeline createResolve(VkPipelineLayout) const;
    ShadowPipelines createShadows(const Description&, ShadowPass) const;

private:
    void createRawFacing(Facing&, Description) const;
    void createBlend(Surfaces&, Description, const SceneSurfaceDemand&) const;
    void createEarlyBlend(const Facing&, const Description&, const SceneSurfaceDemand&, bool strict, bool lit) const;
    void createFamilies(Facing&, const Description&, Facing*, const Description*) const;

    rhi::IRhi& backend_;
    SceneMaterialSampling& sampling_;
    Programs programs_;
    Raster raster_;
    RecordingWorkerPool* workers_;
    std::string materialPath_, shadowPath_;
    // Destruction reverses acquisition, including partially initialized batches.
    rhi::ScopedShaderModule vertex_;
    SceneMaterialSampling::Shader fragment_;
    rhi::ScopedShaderModule outlineVertex_;
    SceneMaterialSampling::Shader outlineFragment_;
    rhi::ScopedShaderModule backgroundVertex_, backgroundFragment_, shadowVertex_;
    SceneMaterialSampling::Shader shadowFragment_;
};
} // namespace azurerender
