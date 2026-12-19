#pragma once

#include "rhi/LocalRead.hpp"
#include "rhi/Rhi.hpp"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace azurerender::rhi {

class VulkanRhi;

// An opt-in, single-sample material pass with two same-pixel inputs.
// First stage outputs radiance, normal, coverage, depth/stencil. The consumer
// replaces radiance. Other outputs are retained for later neighbourhood passes.
// The view owns this object and retires all submissions before resize/destruction.
class VulkanLocalReadPass final {
public:
    struct Setup {
        VkFormat color, normal, depth;
        bool stencil, dynamic;
        unsigned frameSlots, queueFamily;
        std::vector<char> vertex;
        std::array<std::vector<char>, 3> fragments;
    };
    struct Target {
        VkExtent2D extent;
        std::array<VkImage, 3> images;
        std::array<VkImageView, 3> views;
        VkImage depth;
        VkImageView depthView;
        std::array<VkClearValue, 4> clear;
        unsigned slot;
    };
    using Draw = std::function<void(ICommandRecorder&)>;
    VulkanLocalReadPass(VulkanRhi&, const Setup&);
    ~VulkanLocalReadPass();
    VulkanLocalReadPass(const VulkanLocalReadPass&) = delete;
    VulkanLocalReadPass& operator=(const VulkanLocalReadPass&) = delete;
    VkRenderPass materialPass() const noexcept;
    void releaseTargets();
    void record(ICommandRecorder&, const Target&, LocalReadPath, const std::array<float, 4>& controls,
                const Draw&, LocalReadReport*);

private:
    friend class VulkanRhi;
    void prepareVariants(VkPipeline, const VkGraphicsPipelineCreateInfo&);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace azurerender::rhi
