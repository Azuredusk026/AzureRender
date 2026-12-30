#pragma once

#include <vulkan/vulkan_core.h>

#include <optional>

namespace azurerender::rhi {

struct SamplerDesc {
    VkFilter filter = VK_FILTER_LINEAR;
    VkSamplerAddressMode addressU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VkSamplerAddressMode addressV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VkSamplerAddressMode addressW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    float maxLod = 0.0F;
    bool mipmapLinear = true;
    float maxAnisotropy = 1.0F;
    float mipLodBias = 0.0F;
    std::optional<VkFilter> magFilter;
    VkBorderColor borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    VkFilter effectiveMagFilter() const noexcept { return magFilter.value_or(filter); }

    // Core presets only. Custom colours require a separate device feature.
    bool validBorderColor() const noexcept {
        return borderColor >= VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK &&
               borderColor <= VK_BORDER_COLOR_INT_OPAQUE_WHITE;
    }
};

} // namespace azurerender::rhi
