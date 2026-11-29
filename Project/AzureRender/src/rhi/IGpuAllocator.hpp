#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <stdexcept>

// Forward declarations keep the VMA header out of this interface so translation
// units that only allocate do not need to see the implementation details.
struct VmaAllocator_T;
struct VmaAllocation_T;
using VmaAllocator = VmaAllocator_T*;
using VmaAllocation = VmaAllocation_T*;

namespace azurerender::rhi {

// A buffer or image allocation owned by the allocator. Callers pass the whole
// struct back to the matching destroy call so the allocator stays the single
// owner of the backing memory.
struct GpuBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    // Persistently mapped pointer for host-visible allocations, else null.
    void* mapped = nullptr;
    VkDeviceSize size = 0;
    // Unknown backends retain UINT32_MAX and zero property flags.
    std::uint32_t memoryTypeIndex = UINT32_MAX;
    VkMemoryPropertyFlags memoryProperties = 0;
    VkBufferUsageFlags usage = 0;
};

struct GpuImage {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mipLevels = 1;
    std::uint32_t arrayLayers = 1;
    std::uint32_t depth = 1;
};

// Running totals used by the performance baseline to show that a structural
// change reduced allocation pressure.
struct GpuAllocatorStatistics {
    std::uint64_t bufferAllocations = 0;
    std::uint64_t imageAllocations = 0;
    std::uint64_t liveBuffers = 0;
    std::uint64_t liveImages = 0;
    VkDeviceSize bufferBytes = 0;
    VkDeviceSize imageBytes = 0;
    VkDeviceSize liveBufferBytes=0,liveImageBytes=0,deviceLocalPeakBytes=0;
    std::uint64_t bufferMemoryPropertySamples=0;
    VkDeviceSize liveDeviceLocalBufferBytes=0,liveNonDeviceLocalBufferBytes=0;
    VkDeviceSize liveMappedDeviceBufferBytes=0,liveMappedNonLocalDeviceBufferBytes=0;
};

// Allocation interface. The production implementation is GpuAllocator (VMA);
// test backends provide host-backed fakes so recording logic can run without
// a device.
class IGpuAllocator {
public:
    virtual ~IGpuAllocator() = default;

    [[nodiscard]] virtual GpuBuffer createBuffer(
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        bool hostVisible) = 0;
    virtual void destroyBuffer(GpuBuffer& buffer) noexcept = 0;

    [[nodiscard]] virtual GpuImage createImage(
        const VkImageCreateInfo& createInfo,
        bool hostVisible) = 0;
    virtual void destroyImage(GpuImage& image) noexcept = 0;

    [[nodiscard]] virtual GpuImage createImage2D(
        std::uint32_t width,
        std::uint32_t height,
        VkFormat format,
        VkImageUsageFlags usage,
        std::uint32_t mipLevels = 1,
        bool hostVisible = false) = 0;

    [[nodiscard]] GpuImage createImage3D(VkExtent3D extent, VkFormat format,
        VkImageUsageFlags usage, std::uint32_t mipLevels = 1) {
        return createTexture(VK_IMAGE_TYPE_3D, extent, 1, format, usage, mipLevels);
    }

    [[nodiscard]] GpuImage createImage2DArray(VkExtent2D extent, std::uint32_t layers,
        VkFormat format, VkImageUsageFlags usage, std::uint32_t mipLevels = 1) {
        return createTexture(VK_IMAGE_TYPE_2D, {extent.width, extent.height, 1}, layers, format, usage, mipLevels);
    }

    virtual void flush(
        const GpuBuffer& buffer,
        VkDeviceSize offset,
        VkDeviceSize size) = 0;
    virtual void invalidate(const GpuBuffer&,VkDeviceSize offset,VkDeviceSize size)=0;

    [[nodiscard]] virtual const GpuAllocatorStatistics& statistics()
        const noexcept = 0;

private:
    GpuImage createTexture(VkImageType type, VkExtent3D extent, std::uint32_t layers,
        VkFormat format, VkImageUsageFlags usage, std::uint32_t mipLevels) {
        if (!extent.width || !extent.height || !extent.depth || !layers || !mipLevels || !usage || format == VK_FORMAT_UNDEFINED)
            throw std::invalid_argument("Invalid texture extent, layers, mip levels, format or usage");
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = type;
        info.format = format;
        info.extent = extent;
        info.arrayLayers = layers;
        info.mipLevels = mipLevels;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        return createImage(info, false);
    }
};

}  // namespace azurerender::rhi
