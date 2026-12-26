#pragma once

#include "rhi/LocalRead.hpp"
#include "rhi/LocalReadDependency.hpp"
#include "rhi/Rhi.hpp"

#include <array>
#include <chrono>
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
    // One token belongs to one inline pair on the same primary. The image
    // borrowed by the graph remains owned by the view until releaseTargets().
    struct Recording {
        Target target;
        LocalReadReport* report = nullptr;
        std::chrono::steady_clock::time_point start{};
        VkCommandBuffer primary = VK_NULL_HANDLE;
    };
    VkImage radiance(const Target&);
    void retire(unsigned slot, LocalReadReport&);
    void recordMaterial(ICommandRecorder&, Recording&, const LocalReadHandoff&, const Draw&);
    void recordLighting(ICommandRecorder&, Recording&, const LocalReadHandoff&, const std::array<float, 4>&);

private:
    friend class VulkanRhi;
    void prepareVariants(VkPipeline, const VkGraphicsPipelineCreateInfo&);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace azurerender::rhi
