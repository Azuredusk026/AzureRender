#pragma once
#include "render/BloomPyramid.hpp"
#include "render/RenderContext.hpp"
#include "render/features/screen_effects/DisplayPipelines.hpp"

namespace azurerender {

// Optional scene-referred leg of the display feature. The input table
// comes from the display's current frame slot. Only the graded output
// is retained here, with a dedicated framebuffer per in-flight slot.
class SceneLinearPass final {
public:
    SceneLinearPass(const RenderContext&, VkPipelineLayout);
    ~SceneLinearPass();
    SceneLinearPass(const SceneLinearPass&) = delete;
    SceneLinearPass& operator=(const SceneLinearPass&) = delete;

    VkImageView view(unsigned slot) const { return targets_.at(slot).view; }
    RenderGraph::ResourceId schedule(RenderGraph&, unsigned slot, VkDescriptorSet,
        const RenderSettings&, const DisplayPipelines::Grade&, RenderGraph::ResourceId input,
        RenderGraph::ResourceId mask, const BloomPyramid::Inputs*) const;

private:
    void release() noexcept;
    struct Target {
        rhi::GpuImage image{};
        VkImageView view{};
        VkFramebuffer framebuffer{};
    };
    rhi::IRhi& device_;
    VkExtent2D extent_{};
    VkPipelineLayout layout_{};
    VkRenderPass pass_{};
    VkPipeline pipeline_{};
    std::vector<Target> targets_;
};

} // namespace azurerender
