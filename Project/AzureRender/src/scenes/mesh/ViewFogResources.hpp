#pragma once
#include "render/RenderContext.hpp"
#include "render/UniversalResourceData.hpp"
#include "render/scene_passes/SceneMaterialSampling.hpp"
#include "render/RenderGraph.hpp"
#include "render/ViewFogGpu.hpp"
namespace azurerender {
struct ViewFogResources final {
    rhi::IRhi& backend;
    ViewFogGpu gpu;
    FogViewMatch match = FogViewMatch::Disabled;
    std::array<VkPipeline, 2> surface{};
    std::array<std::array<std::array<VkPipeline, 4>, 2>, 2> materials{};
    ViewFogResources(rhi::IRhi& rhi, const ViewFogBinding& binding, unsigned frames,
                     const std::string& shaderDirectory);
    ~ViewFogResources();
    void releasePipelines() noexcept;
    void initializePipelines(SceneMaterialSampling& sampling, const RenderContext& context,
                             const rhi::GraphicsPipelineDesc& base, bool indexed, bool computeSkinning,
                             const std::vector<LoadedAsset>& meshes);
    void update(unsigned frame, const CameraViewDescriptor& camera, std::array<std::uint32_t, 2> extent,
                float projectionAspect, bool ownerVisible);
    VkPipeline materialPipeline(bool additive, bool color, unsigned facing) const;
    void record(rhi::ICommandRecorder& commands, VkPipelineLayout layout, VkDescriptorSet descriptor,
                SceneSubmissionCounters* counters) const;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&);
};
} // namespace azurerender
