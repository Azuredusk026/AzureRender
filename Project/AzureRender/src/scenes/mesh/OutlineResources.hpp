#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "render/OutlineProjectionResources.hpp"
#include "rhi/VulkanLocalReadPass.hpp"

namespace azurerender::mesh {

struct OutlineResources {
    std::unique_ptr<rhi::VulkanLocalReadPass> localPass;
    std::array<GpuTexture, kMaxFramesInFlight> masks;
    std::array<VkFramebuffer, kMaxFramesInFlight> maskFramebuffers{};
    VkRenderPass maskPass = VK_NULL_HANDLE;
    VkExtent2D maskViewExtent{};
    std::uint32_t maskMaxDimension = 0;
    std::unique_ptr<OutlineProjectionResources> projection;
    bool projectionEnabled = false;
};

} // namespace azurerender::mesh
