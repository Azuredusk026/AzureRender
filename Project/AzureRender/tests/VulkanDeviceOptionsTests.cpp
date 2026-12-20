#include "rhi/VulkanRhi.hpp"
#include "support/Check.hpp"

#include <cstdint>
#include <iostream>

using namespace azurerender::rhi;

namespace {
unsigned propertyReads = 0;
unsigned featureReads = 0;
unsigned liveSamplers = 0;
unsigned layoutSets = 0;
unsigned layoutPushBytes = 0;
VkSamplerCreateInfo lastSampler{};
const auto physical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{1});
const auto otherPhysical = reinterpret_cast<VkPhysicalDevice>(std::uintptr_t{2});
} // namespace

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreatePipelineLayout(
    VkDevice, const VkPipelineLayoutCreateInfo* info, const VkAllocationCallbacks*, VkPipelineLayout* out) {
    layoutSets = info->setLayoutCount;
    layoutPushBytes = info->pushConstantRangeCount ? info->pPushConstantRanges->size : 0;
    *out = reinterpret_cast<VkPipelineLayout>(std::uintptr_t{1});
    return VK_SUCCESS;
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroyPipelineLayout(VkDevice, VkPipelineLayout, const VkAllocationCallbacks*) {}

// Intercept the Vulkan calls at the loader boundary. The physical device
// supports both features even when the logical device enables neither.
extern "C" VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures(VkPhysicalDevice, VkPhysicalDeviceFeatures* features) {
    ++featureReads;
    *features = {};
    features->samplerAnisotropy = VK_TRUE;
    features->sampleRateShading = VK_TRUE;
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties(
    VkPhysicalDevice device, VkPhysicalDeviceProperties* properties) {
    ++propertyReads;
    *properties = {};
    properties->apiVersion = VK_API_VERSION_1_3;
    auto& limits = properties->limits;
    limits.maxSamplerAnisotropy = 8.0F;
    limits.maxSamplerLodBias = 2.0F;
    limits.maxStorageBufferRange = 1024;
    limits.maxPerStageDescriptorStorageBuffers = device == otherPhysical ? 2 : 4;
    limits.maxDescriptorSetStorageBuffers = 3;
}

extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkCreateSampler(
    VkDevice, const VkSamplerCreateInfo* info, const VkAllocationCallbacks*, VkSampler* out) {
    lastSampler = *info;
    *out = reinterpret_cast<VkSampler>(std::uintptr_t{++liveSamplers});
    return VK_SUCCESS;
}

extern "C" VKAPI_ATTR void VKAPI_CALL vkDestroySampler(VkDevice, VkSampler, const VkAllocationCallbacks*) {
    --liveSamplers;
}

namespace {
void createSampler(VulkanRhi& backend, float bias, float anisotropy) {
    SamplerDesc desc;
    desc.mipLodBias = bias;
    desc.maxAnisotropy = anisotropy;
    const auto handle = backend.createSampler(desc);
    backend.destroySampler(handle);
    AZURE_TEST_CHECK(liveSamplers == 0);
}

void disabledFeatures(GpuAllocator& allocator) {
    VulkanRhi backend({}, physical, {}, {}, allocator);
    backend.destroyPipelineLayout(backend.createPipelineLayout(VK_NULL_HANDLE, nullptr));
    AZURE_TEST_CHECK(layoutSets == 0 && layoutPushBytes == 0);
    const PushConstantRangeDesc push{VK_SHADER_STAGE_FRAGMENT_BIT, 128};
    const auto set = reinterpret_cast<VkDescriptorSetLayout>(std::uintptr_t{2});
    backend.destroyPipelineLayout(backend.createPipelineLayout(set, &push));
    AZURE_TEST_CHECK(layoutSets == 1 && layoutPushBytes == 128);
    AZURE_TEST_CHECK(!backend.supportsSampleShading());
    AZURE_TEST_CHECK(!backend.supportsExactDepthBias());
    AZURE_TEST_CHECK(!backend.supportsShaderFloatControls2());
    createSampler(backend, 4.0F, 16.0F);
    AZURE_TEST_CHECK(lastSampler.anisotropyEnable == VK_FALSE);
    AZURE_TEST_CHECK(lastSampler.mipLodBias == 2.0F);
    createSampler(backend, -4.0F, 16.0F);
    AZURE_TEST_CHECK(lastSampler.mipLodBias == -2.0F);

    AZURE_TEST_CHECK(backend.supportsFragmentStorageBuffers(1024, 3));
    AZURE_TEST_CHECK(!backend.supportsFragmentStorageBuffers(1025, 1));
    AZURE_TEST_CHECK(!backend.supportsFragmentStorageBuffers(1, 4));
    AZURE_TEST_CHECK(!backend.supportsFragmentStorageBuffers(1, 0));
    AZURE_TEST_CHECK(!backend.supportsFragmentStorageBuffers(0, 1));
}

void enabledFeatures(GpuAllocator& allocator) {
    VulkanRhiOptions options;
    options.enabledFeatures.samplerAnisotropy = VK_TRUE;
    options.enabledFeatures.sampleRateShading = VK_TRUE;
    options.exactDepthBiasEnabled = true;
    options.pipelineCache = reinterpret_cast<VkPipelineCache>(std::uintptr_t{2});
    options.loadedCacheBytes = 0;
    VulkanRhi backend({}, otherPhysical, {}, {}, allocator, options);
    options = {};
    AZURE_TEST_CHECK(backend.supportsFragmentStorageBuffers(1024, 2));
    AZURE_TEST_CHECK(!backend.supportsFragmentStorageBuffers(1024, 3));
    AZURE_TEST_CHECK(backend.supportsSampleShading());
    AZURE_TEST_CHECK(backend.supportsExactDepthBias());
    AZURE_TEST_CHECK(!backend.supportsShaderFloatControls2());
    AZURE_TEST_CHECK(backend.startedWithEmptyPipelineCache());
    createSampler(backend, 0.25F, 16.0F);
    AZURE_TEST_CHECK(lastSampler.mipLodBias == 0.25F);
    AZURE_TEST_CHECK(lastSampler.anisotropyEnable == VK_TRUE);
    AZURE_TEST_CHECK(lastSampler.maxAnisotropy == 8.0F);
    createSampler(backend, 0.0F, 4.0F);
    AZURE_TEST_CHECK(lastSampler.maxAnisotropy == 4.0F);
    createSampler(backend, 0.0F, 1.0F);
    AZURE_TEST_CHECK(lastSampler.anisotropyEnable == VK_FALSE);
}

void cacheState(GpuAllocator& allocator) {
    VulkanRhiOptions options;
    options.shaderFloatControls2Enabled = true;
    options.pipelineCache = reinterpret_cast<VkPipelineCache>(std::uintptr_t{2});
    VulkanRhi unknown({}, {}, {}, {}, allocator, options);
    AZURE_TEST_CHECK(!unknown.startedWithEmptyPipelineCache());
    AZURE_TEST_CHECK(!unknown.supportsFragmentStorageBuffers(1));
    AZURE_TEST_CHECK(unknown.supportsShaderFloatControls2());
    AZURE_TEST_CHECK(!unknown.supportsExactDepthBias());
    options.loadedCacheBytes = 256;
    VulkanRhi warm({}, {}, {}, {}, allocator, options);
    AZURE_TEST_CHECK(!warm.startedWithEmptyPipelineCache());
    options.pipelineCache = VK_NULL_HANDLE;
    options.loadedCacheBytes = 0;
    VulkanRhi absent({}, {}, {}, {}, allocator, options);
    AZURE_TEST_CHECK(!absent.startedWithEmptyPipelineCache());
}
} // namespace

int main() try {
    GpuAllocator allocator;
    disabledFeatures(allocator);
    std::cout << "properties=" << propertyReads << ", features=" << featureReads << '\n';
    AZURE_TEST_CHECK(propertyReads == 1);
    AZURE_TEST_CHECK(featureReads == 0);
    enabledFeatures(allocator);
    cacheState(allocator);
    AZURE_TEST_CHECK(propertyReads == 2);
    AZURE_TEST_CHECK(featureReads == 0);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
