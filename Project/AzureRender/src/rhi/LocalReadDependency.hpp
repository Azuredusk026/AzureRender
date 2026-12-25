#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>
#include <vector>

namespace azurerender::rhi {

// Shared by the graph compiler and render pass / pipeline creation. Input
// locations index the producer's color outputs, not framebuffer attachments.
enum class LocalReadSync { ExternalBarrier, SubpassDependency, LocalReadByRegion };

struct LocalReadInput {
    std::uint32_t resource, location, inputIndex;
};

struct LocalReadHandoff {
    std::uint32_t from, to;
    LocalReadSync sync;
    VkSubpassDependency dependency;
    std::vector<LocalReadInput> inputs;
};

inline VkSubpassDependency localReadDependency(LocalReadSync type, unsigned source, unsigned destination) {
    constexpr auto output = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    constexpr auto write = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkSubpassDependency dependency{source, destination, output, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        write, VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, VK_DEPENDENCY_BY_REGION_BIT};
    if (type == LocalReadSync::ExternalBarrier) {
        dependency.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        dependency.dependencyFlags = 0;
    } else if (type == LocalReadSync::SubpassDependency) {
        // The last subpass is responsible for attachment store operations too.
        dependency.dstStageMask |= output;
        dependency.dstAccessMask |= write;
    }
    return dependency;
}

} // namespace azurerender::rhi
