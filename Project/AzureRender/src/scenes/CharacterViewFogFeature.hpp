#pragma once
#include "scenes/CharacterSceneRenderer.hpp"
#include "render/ViewFogGpu.hpp"
namespace azurerender {
struct CharacterSceneRenderer::ViewFogFeature final : IExecutableRenderFeature {
    rhi::IRhi &backend;
    ViewFogGpu gpu;
    FogViewMatch match = FogViewMatch::Disabled;
    std::array<VkPipeline, 2> surface{};
    std::array<std::array<std::array<VkPipeline, 4>, 2>, 2> materials{};
    ViewFogFeature(rhi::IRhi &rhi, const ViewFogBinding &binding, unsigned frames,
                   const std::string &shaderDirectory);
    ~ViewFogFeature();
    void releasePipelines() noexcept;
    void initializePipelines(CharacterSceneRenderer &owner, const RenderContext &context,
                             const rhi::GraphicsPipelineDesc &base, bool indexed, bool computeSkinning,
                             const LoadedAsset &primary,
                             const std::vector<std::unique_ptr<AdditionalResource>> &additional);
    void update(unsigned frame, const CameraViewDescriptor &camera, std::array<std::uint32_t, 2> extent,
                float projectionAspect, bool ownerVisible);
    VkPipeline materialPipeline(bool additive, bool color, unsigned facing) const;
    void record(rhi::ICommandRecorder &commands, VkPipelineLayout layout, VkDescriptorSet descriptor,
                SceneSubmissionCounters *counters) const;
    std::string_view name() const noexcept override { return "character.fog"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::ComputePrepass; }
    void attach(const RenderContext &) override {}
    void prepare(const SceneFrameData &) override {}
    void detach(const RenderContext &) noexcept override { releasePipelines(); }
    void declarePasses(RenderGraph &, const SceneGraphResources &, const RenderContext &,
                       RenderGraphBlackboard &) override;
};
} // namespace azurerender
