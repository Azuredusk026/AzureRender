#pragma once
#include "rhi/GpuAllocator.hpp"
#include "rhi/VulkanRhi.hpp"
#include "rhi/VulkanDepthBias.hpp"
#include "rhi/QueueOwnership.hpp"
#include <atomic>
#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>

namespace azurerender::test {
inline void vkRequire(VkResult result,const char* operation) {
    if(result!=VK_SUCCESS) throw std::runtime_error(std::string(operation)+": "+std::to_string(result));
}

class VulkanFeatureUnavailable : public std::runtime_error {public:using std::runtime_error::runtime_error;};

// Standalone compute host. Production RHI and allocation implementations are
// exercised without constructing a window, world or application renderer.
class VulkanComputeFixture {
public:
    VkInstance instance=VK_NULL_HANDLE;
    VkPhysicalDevice physical=VK_NULL_HANDLE;
    VkDevice device=VK_NULL_HANDLE;
    VkQueue queue=VK_NULL_HANDLE;
    VkCommandPool pool=VK_NULL_HANDLE;
    VkPhysicalDeviceProperties properties{};
    std::uint32_t family=0,timestampBits=0;
    std::uint32_t computeFamily=VK_QUEUE_FAMILY_IGNORED;
    VkQueue computeQueue=VK_NULL_HANDLE;
    std::atomic<unsigned> errors{0};
    rhi::GpuAllocator allocator;
    VkPhysicalDeviceFeatures enabledFeatures{};
    std::unique_ptr<rhi::VulkanRhi> backend;

    explicit VulkanComputeFixture(bool graphics=false,bool sampleShading=false,bool exactDepthBias=false,bool primitiveIdentity=false,bool quadControl=false,bool fragmentAtomics=false,bool captureWarnings=false,bool anisotropy=false,bool bindless=false,const std::string& requestedDevice={},bool separateCompute=false) {
        try {
            VkApplicationInfo application{VK_STRUCTURE_TYPE_APPLICATION_INFO};
            application.pApplicationName="AzureRender Compute Contract";application.apiVersion=VK_API_VERSION_1_3;
            const char* layer="VK_LAYER_KHRONOS_validation";const char* extension=VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
            VkValidationFeatureEnableEXT enabled=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
            VkValidationFeaturesEXT validation{VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT};
            validation.enabledValidationFeatureCount=1;validation.pEnabledValidationFeatures=&enabled;
            VkInstanceCreateInfo create{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
            create.pApplicationInfo=&application;create.enabledLayerCount=1;create.ppEnabledLayerNames=&layer;
            create.enabledExtensionCount=1;create.ppEnabledExtensionNames=&extension;create.pNext=&validation;
            vkRequire(vkCreateInstance(&create,nullptr,&instance),"vkCreateInstance");
            VkDebugUtilsMessengerCreateInfoEXT debug{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
            debug.messageSeverity=VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            if(captureWarnings)debug.messageSeverity|=VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
            debug.messageType=VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT|VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            debug.pUserData=this;
            debug.pfnUserCallback=[](VkDebugUtilsMessageSeverityFlagBitsEXT,VkDebugUtilsMessageTypeFlagsEXT,
                const VkDebugUtilsMessengerCallbackDataEXT* data,void* user)->VkBool32 {
                ++static_cast<VulkanComputeFixture*>(user)->errors;std::cerr<<data->pMessage<<'\n';return VK_FALSE;
            };
            const auto make=reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkCreateDebugUtilsMessengerEXT"));
            if(!make) throw std::runtime_error("Validation debug messenger is unavailable");
            vkRequire(make(instance,&debug,nullptr,&messenger_),"vkCreateDebugUtilsMessengerEXT");
            std::uint32_t count=0;vkRequire(vkEnumeratePhysicalDevices(instance,&count,nullptr),"vkEnumeratePhysicalDevices");
            std::vector<VkPhysicalDevice> devices(count);vkRequire(vkEnumeratePhysicalDevices(instance,&count,devices.data()),"vkEnumeratePhysicalDevices");
            for(auto candidate:devices) {
                VkPhysicalDeviceProperties value{};vkGetPhysicalDeviceProperties(candidate,&value);
                if(!requestedDevice.empty()&&std::string(value.deviceName).find(requestedDevice)==std::string::npos)continue;
                if(physical==VK_NULL_HANDLE || value.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) physical=candidate;
                if(value.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) break;
            }
            if(physical==VK_NULL_HANDLE) throw std::runtime_error("No Vulkan compute device");
            vkGetPhysicalDeviceProperties(physical,&properties);
            vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,nullptr);
            std::vector<VkQueueFamilyProperties> families(count);vkGetPhysicalDeviceQueueFamilyProperties(physical,&count,families.data());
            bool found=false;
            for(std::uint32_t index=0;index<count;++index) if((families[index].queueFlags&VK_QUEUE_COMPUTE_BIT)!=0
                &&(!graphics||(families[index].queueFlags&VK_QUEUE_GRAPHICS_BIT)!=0)) {
                family=index;timestampBits=families[index].timestampValidBits;found=true;break;
            }
            if(!found || !timestampBits) throw std::runtime_error("Compute queue with timestamps is required");
            const float priority=1;
            VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queueInfo.queueFamilyIndex=family;queueInfo.queueCount=1;queueInfo.pQueuePriorities=&priority;
            std::vector<VkDeviceQueueCreateInfo> queueInfos{queueInfo};
            if(separateCompute) {
                computeFamily=rhi::dedicatedComputeFamily(families,family);
                if(computeFamily!=VK_QUEUE_FAMILY_IGNORED) {
                    queueInfos.push_back(queueInfo);
                    queueInfos.back().queueFamilyIndex=computeFamily;
                }
            }
            VkPhysicalDeviceFeatures features{};vkGetPhysicalDeviceFeatures(physical,&features);
            auto& used = enabledFeatures;
            used.shaderStorageImageExtendedFormats = features.shaderStorageImageExtendedFormats;
            if(anisotropy&&!features.samplerAnisotropy)throw VulkanFeatureUnavailable("Sampler anisotropy is unavailable");
            used.samplerAnisotropy=anisotropy?VK_TRUE:VK_FALSE;
            if(primitiveIdentity&&!features.geometryShader)throw VulkanFeatureUnavailable("Fragment primitive identity is unavailable");
            used.geometryShader=primitiveIdentity?VK_TRUE:VK_FALSE;
            if(fragmentAtomics&&!features.fragmentStoresAndAtomics)throw VulkanFeatureUnavailable("Fragment storage atomics are unavailable");
            used.fragmentStoresAndAtomics=fragmentAtomics?VK_TRUE:VK_FALSE;
            used.sampleRateShading=sampleShading?features.sampleRateShading:VK_FALSE;
            if(graphics){
                if(!features.independentBlend)throw std::runtime_error("Graphics fixture requires independent attachment blending");
                used.independentBlend=VK_TRUE;used.samplerAnisotropy=features.samplerAnisotropy;
            }
            VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
            deviceInfo.queueCreateInfoCount=static_cast<std::uint32_t>(queueInfos.size());deviceInfo.pQueueCreateInfos=queueInfos.data();deviceInfo.pEnabledFeatures=&used;
            VkPhysicalDeviceDepthBiasControlFeaturesEXT biasFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_BIAS_CONTROL_FEATURES_EXT};
            const char* biasExtension=VK_EXT_DEPTH_BIAS_CONTROL_EXTENSION_NAME;
            if(exactDepthBias){
                biasFeatures=rhi::queryExactDepthBias(physical);
                if(!biasFeatures.depthBiasExact)throw std::runtime_error("Exact depth bias is unavailable");
                deviceInfo.pNext=&biasFeatures;deviceInfo.enabledExtensionCount=1;deviceInfo.ppEnabledExtensionNames=&biasExtension;
            }
            VkPhysicalDeviceShaderQuadControlFeaturesKHR quad{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_QUAD_CONTROL_FEATURES_KHR};
            VkPhysicalDeviceShaderMaximalReconvergenceFeaturesKHR reconvergence{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_MAXIMAL_RECONVERGENCE_FEATURES_KHR};
            VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures demote{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES};
            std::vector<const char*> optionalExtensions;
            if(exactDepthBias)optionalExtensions.push_back(biasExtension);
            if(quadControl){
                quad.pNext=&reconvergence;reconvergence.pNext=&demote;VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};available.pNext=&quad;
                vkGetPhysicalDeviceFeatures2(physical,&available);
                if(!quad.shaderQuadControl||!reconvergence.shaderMaximalReconvergence||!demote.shaderDemoteToHelperInvocation)throw VulkanFeatureUnavailable("Quad control and reconvergence are unavailable");
                demote.pNext=const_cast<void*>(deviceInfo.pNext);deviceInfo.pNext=&quad;
                optionalExtensions.push_back(VK_KHR_SHADER_QUAD_CONTROL_EXTENSION_NAME);
                optionalExtensions.push_back(VK_KHR_SHADER_MAXIMAL_RECONVERGENCE_EXTENSION_NAME);
            }
            deviceInfo.enabledExtensionCount=static_cast<std::uint32_t>(optionalExtensions.size());deviceInfo.ppEnabledExtensionNames=optionalExtensions.data();
            VkPhysicalDeviceVulkan12Features indexing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
            if(bindless){
                VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};available.pNext=&indexing;
                vkGetPhysicalDeviceFeatures2(physical,&available);
                if(!indexing.runtimeDescriptorArray||!indexing.shaderSampledImageArrayNonUniformIndexing)
                    throw VulkanFeatureUnavailable("Bindless sampled image indexing is unavailable");
                indexing={VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
                indexing.runtimeDescriptorArray=indexing.shaderSampledImageArrayNonUniformIndexing=VK_TRUE;
                indexing.pNext=const_cast<void*>(deviceInfo.pNext);deviceInfo.pNext=&indexing;
            }
            vkRequire(vkCreateDevice(physical,&deviceInfo,nullptr,&device),"vkCreateDevice");
            vkGetDeviceQueue(device,family,0,&queue);
            if(computeFamily!=VK_QUEUE_FAMILY_IGNORED)vkGetDeviceQueue(device,computeFamily,0,&computeQueue);
            VkCommandPoolCreateInfo commandInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};commandInfo.queueFamilyIndex=family;
            vkRequire(vkCreateCommandPool(device,&commandInfo,nullptr,&pool),"vkCreateCommandPool");
            allocator.initialize(instance,physical,device,VK_API_VERSION_1_3);
            rhi::VulkanRhiOptions options;
            options.enabledFeatures = used;
            options.exactDepthBiasEnabled = exactDepthBias;
            backend = std::make_unique<rhi::VulkanRhi>(device, physical, queue, pool, allocator, options);
        } catch(...) {close();throw;}
    }
    ~VulkanComputeFixture() {close();}
    VulkanComputeFixture(const VulkanComputeFixture&)=delete;
    VulkanComputeFixture& operator=(const VulkanComputeFixture&)=delete;

    void submit(const std::function<void(rhi::ICommandRecorder&,VkCommandBuffer)>& record) {
        VkCommandBuffer command=VK_NULL_HANDLE;
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool=pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
        vkRequire(vkAllocateCommandBuffers(device,&allocate,&command),"vkAllocateCommandBuffers");
        try {
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkRequire(vkBeginCommandBuffer(command,&begin),"vkBeginCommandBuffer");
            rhi::VulkanCommandRecorder recorder(command);record(recorder,command);
            vkRequire(vkEndCommandBuffer(command),"vkEndCommandBuffer");
            VkSubmitInfo submission{VK_STRUCTURE_TYPE_SUBMIT_INFO};submission.commandBufferCount=1;submission.pCommandBuffers=&command;
            vkRequire(vkQueueSubmit(queue,1,&submission,VK_NULL_HANDLE),"vkQueueSubmit");
            vkRequire(vkQueueWaitIdle(queue),"vkQueueWaitIdle");
        } catch(...) {vkDeviceWaitIdle(device);vkFreeCommandBuffers(device,pool,1,&command);throw;}
        vkFreeCommandBuffers(device,pool,1,&command);
    }
    void close() noexcept {
        if(device) vkDeviceWaitIdle(device);
        backend.reset();allocator.shutdown();
        if(pool) vkDestroyCommandPool(device,pool,nullptr);
        if(device) vkDestroyDevice(device,nullptr);
        if(messenger_) {
            const auto destroy=reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance,"vkDestroyDebugUtilsMessengerEXT"));
            if(destroy) destroy(instance,messenger_,nullptr);
        }
        if(instance) vkDestroyInstance(instance,nullptr);
        instance=VK_NULL_HANDLE;device=VK_NULL_HANDLE;pool=VK_NULL_HANDLE;messenger_=VK_NULL_HANDLE;
    }
private:
    VkDebugUtilsMessengerEXT messenger_=VK_NULL_HANDLE;
};
}
