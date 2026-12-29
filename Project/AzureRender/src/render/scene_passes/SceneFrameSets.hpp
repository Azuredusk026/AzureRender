#pragma once
#include "rhi/Rhi.hpp"
#include <array>

namespace azurerender {

using SceneSetLayouts = std::array<VkDescriptorSetLayout, 3>;

// The two slot handles remain fixed across material changes. A draw freezes
// these values with its other frame inputs before dispatch to a worker.
struct SceneFrameSets {
    VkDescriptorSet view{};
    VkDescriptorSet features{};

    void bindCompute(rhi::ICommandRecorder& commands, VkPipelineLayout layout, VkDescriptorSet material) const {
        const VkDescriptorSet sets[]{view, material, features};
        commands.bindComputeDescriptorSets(layout, sets, 3);
    }

    void bind(rhi::ICommandRecorder& commands, VkPipelineLayout layout, VkDescriptorSet material) const {
        const VkDescriptorSet sets[]{view, material, features};
        commands.bindGraphicsDescriptorSets(layout, sets, 3);
    }
};

} // namespace azurerender
