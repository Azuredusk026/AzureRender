#pragma once

#include <vulkan/vulkan.h>
#include <cstdint>

namespace azurerender {
namespace rhi {
class IGpuAllocator;
class IRhi;
}
class RecordingWorkerPool;

// Borrowed from the device owner. A device generation fixes these capabilities
// and limits for all its views. Views never release the allocator or backend.
struct RenderDeviceContext {
    VkDevice device = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;
    rhi::IGpuAllocator* allocator = nullptr;
    rhi::IRhi* rhi = nullptr;
    RecordingWorkerPool* preparationWorkers = nullptr;
    std::uint32_t maxFramesInFlight = 2;

    VkPhysicalDeviceLimits descriptorLimits{};
    bool bindlessTextures = false;
    bool rgba16fStorageImage = false;
    bool computeShaders = false;
    bool multiDrawIndirect = false;
    std::uint32_t maxDrawIndirectCount = 1;
    bool fragmentPrimitiveIdentity = false;
    bool fragmentStorageAtomics = false;
    bool fragmentQuadControl = false;
    bool localReadEnabled = false;
};
} // namespace azurerender
