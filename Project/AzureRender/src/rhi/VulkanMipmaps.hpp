#pragma once
#include "rhi/IGpuAllocator.hpp"

namespace azurerender::rhi {
void recordMipmaps(VkCommandBuffer commandBuffer, const GpuImage& image,
                   std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels);
} // namespace azurerender::rhi
