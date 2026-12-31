#pragma once

#include "render/BloomPyramid.hpp"
#include "render/features/bloom/ProgressiveBloomPlan.hpp"

namespace azurerender {

// All images, descriptor sets and pipelines belong to an output generation.
// Graph recording only borrows the slot and a copy of its push constants.
class ProgressiveBloom final {
public:
    ProgressiveBloom(rhi::IRhi&, VkExtent2D, unsigned levels, VkDeviceSize budget,
                     const std::vector<VkImageView>& sources, const std::vector<char>& code,
                     BloomReconstruction mode, unsigned resolution);
    ~ProgressiveBloom();
    ProgressiveBloom(const ProgressiveBloom&) = delete;
    ProgressiveBloom& operator=(const ProgressiveBloom&) = delete;

    const ProgressiveBloomPlan& plan() const noexcept { return plan_; }
    ComputeProgram& program() noexcept { return *pipeline_; }
    VkDeviceSize allocatedBytes() const noexcept { return allocated_; }
    VkImageView view(unsigned index) const { return slots_.at(index).images.back().view; }
    VkSampler sampler() const noexcept { return linear_; }
    BloomPyramid::Inputs schedule(RenderGraph&, unsigned slot, RenderGraph::ResourceId source,
                                   float threshold, float softKnee, float spread) const;

private:
    struct Image {
        rhi::GpuImage storage{};
        VkImageView view{};
        VkDescriptorSet descriptor{};
    };
    struct Slot {
        VkImageView source{};
        std::vector<Image> images;
    };

    void release() noexcept;
    rhi::IRhi& rhi_;
    ProgressiveBloomPlan plan_;
    std::vector<Slot> slots_;
    VkDeviceSize allocated_ = 0;
    VkSampler linear_{};
    VkDescriptorSetLayout setLayout_{};
    VkDescriptorPool pool_{};
    VkPipelineLayout layout_{};
    std::unique_ptr<ComputeProgram> pipeline_;
};
} // namespace azurerender
