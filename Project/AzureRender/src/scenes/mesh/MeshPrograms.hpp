#pragma once
#include "scenes/mesh/MeshResources.hpp"

namespace azurerender::mesh {
struct MeshFeatureSet;
enum class TargetChange { Viewport, Swapchain };

// Material layouts, descriptor tables and shader variants share the same
// capabilities. Changes to view extents can rebuild descriptors independently.
class MeshPrograms final {
public:
    MeshPrograms(MeshResources& data, MeshFeatureSet& features, bool localLighting)
        : data_(data), features_(features), localLighting_(localLighting) {}
    void createGraphicsPipeline(const RenderContext&);
    void resizeTargets(const RenderContext&, TargetChange);
    void releaseView(const RenderContext&);
    void invalidateHistory() noexcept;
    void releaseGraphicsPipelines() noexcept;
    void createUniformBuffers(bool referenceObjectRaster, float maximumSamplerLodBias);
    void rebuildSceneBindings();
    void releaseBindings();

private:
    MeshResources& data_;
    MeshFeatureSet& features_;
    const bool localLighting_;
    bool retainPass(const RenderContext&);
    void rebuildColorTargets(const RenderContext&);
    void createShadingBuffers(float maximumSamplerLodBias);
    void writeSceneDescriptors(const SceneDescriptorBindings::Sets& sets);
    struct PipelineBuild;
    void populateGraphicsPipelines(const RenderContext&, ScenePipelineResources::View&);
    void createOpaquePipelines(const PipelineBuild&);
    void createSnapshotDepthPipelines(const PipelineBuild&);
    void createOutlinePipelines(const PipelineBuild&, const rhi::GraphicsPipelineDesc&);
    void createViewPipelines(const PipelineBuild&, const rhi::GraphicsPipelineDesc&);
};
} // namespace azurerender::mesh
