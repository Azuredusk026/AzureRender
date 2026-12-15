#pragma once
#include <vulkan/vulkan.h>

namespace azurerender {
// Device creation keeps separateDepthStencilLayouts disabled. Sampled views
// may expose depth alone, but layout barriers cover both aspects.
constexpr VkImageAspectFlags depthBarrierAspects(VkFormat format) noexcept {
    switch (format) {
    case VK_FORMAT_D16_UNORM_S8_UINT:
    case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_D32_SFLOAT_S8_UINT:
        return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    default:
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    }
}
static_assert(depthBarrierAspects(VK_FORMAT_D32_SFLOAT) == VkImageAspectFlags{VK_IMAGE_ASPECT_DEPTH_BIT});
static_assert(depthBarrierAspects(VK_FORMAT_D24_UNORM_S8_UINT) == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
static_assert(depthBarrierAspects(VK_FORMAT_D32_SFLOAT_S8_UINT) == (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
} // namespace azurerender
