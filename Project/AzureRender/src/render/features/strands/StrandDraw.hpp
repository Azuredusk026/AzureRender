#pragma once

#include "render/features/FeatureColorPass.hpp"
#include "render/features/strands/StrandGroom.hpp"

namespace azurerender::strands {

struct RibbonBatch {
    VkDescriptorSet set;
    unsigned segments, count;
    RenderGraph::ResourceId roots, anchors, dynamics, frame;
};

// All surfaces in the view share the same depth test and optical-depth accumulation.
class StrandDraw {
public:
    StrandDraw(const RenderDeviceContext&, const RenderViewContext&, VkPipelineLayout);
    ~StrandDraw();
    StrandDraw(const StrandDraw&) = delete;
    StrandDraw& operator=(const StrandDraw&) = delete;
    void schedule(RenderGraph&, const SceneGraphResources&, unsigned slot, std::vector<RibbonBatch>);

private:
    rhi::IRhi& gpu_;
    VkExtent2D extent_{};
    VkPipelineLayout layout_{};
    std::unique_ptr<FeatureTexture> radiance_, weights_;
    FeatureBuffer indices_;
    FeatureSampler sampler_;
    FeatureBindings textures_;
    FeatureColorPass composite_;
    VkRenderPass pass_{};
    VkPipeline pipeline_{};
    std::map<VkImageView, VkFramebuffer> frames_;
};
} // namespace azurerender::strands
