#include "app/DeviceSwapchainHost.hpp"
#include "platform/HostFrontend.hpp"
#include "rhi/VulkanResult.hpp"
#include "rhi/PipelineInspection.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include "rhi/QueueOwnership.hpp"
#include "rhi/VulkanDepthBias.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "diagnostics/GpuCapabilityReport.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include <algorithm>
#include <set>

namespace azurerender {
using rhi::vkCheck;
namespace {
constexpr std::array<const char*, 1> kValidationLayers = {
    "VK_LAYER_KHRONOS_validation",
};

constexpr std::array<const char*, 1> kDeviceExtensions = {
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
};


VkResult createDebugUtilsMessenger(
    const VkInstance instance,
    const VkDebugUtilsMessengerCreateInfoEXT* createInfo,
    VkDebugUtilsMessengerEXT* messenger) {
    const auto function = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
    return function != nullptr
        ? function(instance, createInfo, nullptr, messenger)
        : VK_ERROR_EXTENSION_NOT_PRESENT;
}

void destroyDebugUtilsMessenger(
    const VkInstance instance,
    const VkDebugUtilsMessengerEXT messenger) {
    const auto function = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
        vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
    if (function != nullptr) {
        function(instance, messenger, nullptr);
    }
}

} // namespace

DeviceSwapchainHost::DeviceSwapchainHost(FrameSyncDispatch dispatch) : sync_(dispatch) {}
DeviceSwapchainHost::~DeviceSwapchainHost() { close(); }

void DeviceSwapchainHost::open(HostFrontend& frontend, const DeviceOptions& options, std::size_t slots) {
    if (info_.instance || !slots) throw std::logic_error("Invalid device initialization");
    try {
        slots_ = slots;
        RuntimeDiagnostics::instance().print("gpu", "Validation layer: "
            + std::string(kEnableValidation ? "enabled" : "disabled"));
        timing_.request(options.presentTimingEnabled);
        createInstance(frontend);
        setupDebugMessenger();
        surface_ = frontend.createSurface(info_.instance);
        pickPhysicalDevice(options);
        auto& diagnostics = RuntimeDiagnostics::instance();
        diagnostics.info("startup", "Starting logical device");
        const auto started = std::chrono::steady_clock::now();
        createLogicalDevice(options);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        diagnostics.info("startup", "Completed logical device in " + std::to_string(elapsed) + " ms");
        gpuAllocator_.initialize(info_.instance, info_.physicalDevice, info_.device, VK_API_VERSION_1_3);
        sync_.initialize(info_.device, slots, usesWindowSurface());
    } catch (...) {
        close();
        throw;
    }
}

void DeviceSwapchainHost::close() noexcept {
    if (info_.device) {
        vkDeviceWaitIdle(info_.device);
        releaseOutput();
        sync_.close();
        pipelineInspection_.reset();
        gpuAllocator_.shutdown();
        vkDestroyDevice(info_.device, nullptr);
    }
    if (surface_) vkDestroySurfaceKHR(info_.instance, surface_, nullptr);
    if (debugMessenger_) destroyDebugUtilsMessenger(info_.instance, debugMessenger_);
    if (info_.instance) vkDestroyInstance(info_.instance, nullptr);
    surface_ = VK_NULL_HANDLE;
    debugMessenger_ = VK_NULL_HANDLE;
    output_ = {};
    info_ = {};
    slots_ = 0;
}

void DeviceSwapchainHost::createInstance(HostFrontend& frontend) {
    if (kEnableValidation && !checkValidationLayerSupport()) {
        throw std::runtime_error("VK_LAYER_KHRONOS_validation is unavailable");
    }

    VkApplicationInfo applicationInfo{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    applicationInfo.pApplicationName = "AzureRender";
    applicationInfo.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    applicationInfo.pEngineName = "AzureRender";
    applicationInfo.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    applicationInfo.apiVersion = VK_API_VERSION_1_3;

    auto extensions = requiredInstanceExtensions(frontend);
    timing_.instanceExtensions(extensions);
    VkInstanceCreateInfo createInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    createInfo.pApplicationInfo = &applicationInfo;
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{};
    if (kEnableValidation) {
        createInfo.enabledLayerCount = static_cast<std::uint32_t>(kValidationLayers.size());
        createInfo.ppEnabledLayerNames = kValidationLayers.data();
        populateDebugMessengerCreateInfo(debugCreateInfo);
        createInfo.pNext = &debugCreateInfo;
    }

    VkInstance created = VK_NULL_HANDLE;
    vkCheck(vkCreateInstance(&createInfo, nullptr, &created), "vkCreateInstance");
    info_.instance = created;
}

void DeviceSwapchainHost::setupDebugMessenger() {
    if (!kEnableValidation) {
        return;
    }

    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    populateDebugMessengerCreateInfo(createInfo);
    VkDebugUtilsMessengerEXT created = VK_NULL_HANDLE;
    vkCheck(
        createDebugUtilsMessenger(info_.instance, &createInfo, &created),
        "vkCreateDebugUtilsMessengerEXT");
    debugMessenger_ = created;
}

void DeviceSwapchainHost::pickPhysicalDevice(const DeviceOptions& options) {
    std::uint32_t deviceCount = 0;
    vkCheck(vkEnumeratePhysicalDevices(info_.instance, &deviceCount, nullptr), "vkEnumeratePhysicalDevices");
    if (deviceCount == 0) {
        throw std::runtime_error("No Vulkan-capable GPU was found");
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkCheck(
        vkEnumeratePhysicalDevices(info_.instance, &deviceCount, devices.data()),
        "vkEnumeratePhysicalDevices");

    for (const auto device : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU
            && isDeviceSuitable(device)) {
            info_.physicalDevice = device;
            break;
        }
    }
    if (info_.physicalDevice == VK_NULL_HANDLE) {
        const auto iterator = std::find_if(
            devices.begin(),
            devices.end(),
            [this](const VkPhysicalDevice device) { return isDeviceSuitable(device); });
        if (iterator != devices.end()) {
            info_.physicalDevice = *iterator;
        }
    }
    if (info_.physicalDevice == VK_NULL_HANDLE) {
        throw std::runtime_error(usesWindowSurface()
            ? "No GPU supports the required graphics/present queues and swapchain"
            : "No GPU supports the required graphics queue");
    }

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(info_.physicalDevice, &properties);
    info_.properties = properties;
    info_.selectedGpuName = properties.deviceName;
    info_.uploadRingAlignment = std::max<VkDeviceSize>(
        properties.limits.minUniformBufferOffsetAlignment,
        properties.limits.nonCoherentAtomSize);
    VkPhysicalDeviceVulkan12Features vulkan12Features{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceFeatures2 features2{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    features2.pNext = &vulkan12Features;
    vkGetPhysicalDeviceFeatures2(info_.physicalDevice, &features2);
    info_.indirectFirstInstanceSupported = features2.features.drawIndirectFirstInstance == VK_TRUE;
    info_.multiDrawIndirectSupported = features2.features.multiDrawIndirect == VK_TRUE;
    info_.computeShaderSupported = false;
    info_.bindlessTexturesSupported =
        vulkan12Features.runtimeDescriptorArray == VK_TRUE
        && vulkan12Features.shaderSampledImageArrayNonUniformIndexing
            == VK_TRUE;
    info_.timestampPeriodNanoseconds = properties.limits.timestampPeriod;
    const QueueFamilyIndices queueIndices =
        findQueueFamilies(info_.physicalDevice);
    std::uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(
        info_.physicalDevice,
        &queueFamilyCount,
        nullptr);
    std::vector<VkQueueFamilyProperties> queueProperties(
        queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(
        info_.physicalDevice,
        &queueFamilyCount,
        queueProperties.data());
    info_.timestampValidBits =
        queueProperties.at(*queueIndices.graphics).timestampValidBits;
    info_.computeShaderSupported =
        (queueProperties.at(*queueIndices.graphics).queueFlags
         & VK_QUEUE_COMPUTE_BIT) != 0;
    VkFormatProperties hdrSceneColorProperties{};
    vkGetPhysicalDeviceFormatProperties(
        info_.physicalDevice,
        kHdrSceneColorFormat,
        &hdrSceneColorProperties);
    constexpr VkFormatFeatureFlags kRequiredHdrSceneColorFeatures =
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT
        | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT
        | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    info_.hdrSceneColorFormatSupported =
        (hdrSceneColorProperties.optimalTilingFeatures
         & kRequiredHdrSceneColorFeatures)
        == kRequiredHdrSceneColorFeatures;
    info_.rgba16fStorageImageSupported =
        (hdrSceneColorProperties.optimalTilingFeatures
         & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)
        == VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    if (options.gpuTimingEnabled && info_.timestampValidBits == 0) {
        throw std::runtime_error(
            "Selected graphics queue does not support timestamp queries");
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu", "Selected GPU: " + info_.selectedGpuName);
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu",
        "HDR scene color candidate: VK_FORMAT_R16G16B16A16_SFLOAT ("
            + std::string(info_.hdrSceneColorFormatSupported ? "supported" : "unsupported")
            + ")");
    if (!info_.hdrSceneColorFormatSupported) {
        throw std::runtime_error(
            "Selected GPU does not support the required RGBA16F sampled, "
            "color-attachment, and color-blend features");
    }
    if (options.gpuTimingEnabled) {
        azurerender::RuntimeDiagnostics::instance().print(
            "gpu",
            "GPU timing: enabled, timestamp period "
                + std::to_string(info_.timestampPeriodNanoseconds) + " ns, "
                + std::to_string(info_.timestampValidBits) + " valid bits");
    }
}

void DeviceSwapchainHost::createLogicalDevice(const DeviceOptions& options) {
    const QueueFamilyIndices indices = findQueueFamilies(info_.physicalDevice);
    info_.graphicsQueueFamily = *indices.graphics;
    info_.presentQueueFamily = *indices.present;
    std::uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(info_.physicalDevice, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(info_.physicalDevice, &familyCount, families.data());
    families.resize(familyCount);
    info_.computeQueueFamily = azurerender::rhi::dedicatedComputeFamily(families, info_.graphicsQueueFamily);
    std::set uniqueFamilies = {*indices.graphics, *indices.present};
    if (info_.computeQueueFamily != VK_QUEUE_FAMILY_IGNORED) uniqueFamilies.insert(info_.computeQueueFamily);
    const float priority = 1.0F;
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    queueCreateInfos.reserve(uniqueFamilies.size());

    for (const std::uint32_t family : uniqueFamilies) {
        VkDeviceQueueCreateInfo queueCreateInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        queueCreateInfo.queueFamilyIndex = family;
        queueCreateInfo.queueCount = 1;
        queueCreateInfo.pQueuePriorities = &priority;
        queueCreateInfos.push_back(queueCreateInfo);
    }

    VkPhysicalDeviceFeatures deviceFeatures{};
    // Required so scene renderers (e.g. the blackhole tracer) can use a
    // zero-write World Normal attachment next to a written Scene Color.
    deviceFeatures.independentBlend = VK_TRUE;
    VkPhysicalDeviceFeatures supportedSampler{};vkGetPhysicalDeviceFeatures(info_.physicalDevice,&supportedSampler);
    deviceFeatures.samplerAnisotropy=supportedSampler.samplerAnisotropy;
    deviceFeatures.sampleRateShading=supportedSampler.sampleRateShading;
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS) || defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    info_.fragmentPrimitiveIdentity=supportedSampler.geometryShader==VK_TRUE;
    deviceFeatures.geometryShader=info_.fragmentPrimitiveIdentity?VK_TRUE:VK_FALSE;
#else
    VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 radianceProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    radianceProperties.pNext = &subgroup;
    vkGetPhysicalDeviceProperties2(info_.physicalDevice, &radianceProperties);
    info_.fragmentPrimitiveIdentity = !options.disableSurfaceRadianceReuse
        && azurerender::OpaqueRadianceCache::supportsShaders(subgroup,
            supportedSampler.geometryShader == VK_TRUE, supportedSampler.fragmentStoresAndAtomics == VK_TRUE);
    deviceFeatures.geometryShader = info_.fragmentPrimitiveIdentity ? VK_TRUE : VK_FALSE;
    deviceFeatures.fragmentStoresAndAtomics = deviceFeatures.geometryShader;
#endif
    deviceFeatures.drawIndirectFirstInstance = info_.indirectFirstInstanceSupported ? VK_TRUE : VK_FALSE;
    deviceFeatures.multiDrawIndirect = info_.multiDrawIndirectSupported ? VK_TRUE : VK_FALSE;
    VkPhysicalDeviceVulkan12Features vulkan12Features{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    if (info_.bindlessTexturesSupported && !options.bindlessDisabled) {
        vulkan12Features.runtimeDescriptorArray = VK_TRUE;
        vulkan12Features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    }
    VkDeviceCreateInfo createInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    std::uint32_t extensionCount = 0;
    vkCheck(vkEnumerateDeviceExtensionProperties(info_.physicalDevice, nullptr, &extensionCount, nullptr),
            "vkEnumerateDeviceExtensionProperties(inspection count)");
    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    vkCheck(vkEnumerateDeviceExtensionProperties(info_.physicalDevice, nullptr, &extensionCount, availableExtensions.data()),
            "vkEnumerateDeviceExtensionProperties(inspection)");
    availableExtensions.resize(extensionCount);
    const bool inspectionExtension = std::any_of(availableExtensions.begin(), availableExtensions.end(),
        [](const auto& extension) { return std::strcmp(extension.extensionName,
            VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME) == 0; });
    VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR inspectionFeatures{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR};
    if (inspectionExtension) {
        VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        available.pNext = &inspectionFeatures;
        vkGetPhysicalDeviceFeatures2(info_.physicalDevice, &available);
    }
    const bool inspectionSupported = inspectionExtension && inspectionFeatures.pipelineExecutableInfo == VK_TRUE;
    const bool inspectionEnabled = inspectionSupported && !options.pipelineInspectionDisabled;
    std::vector<const char*> enabledExtensions;
    if (usesWindowSurface()) enabledExtensions.assign(kDeviceExtensions.begin(), kDeviceExtensions.end());
    if (inspectionEnabled) {
        enabledExtensions.push_back(VK_KHR_PIPELINE_EXECUTABLE_PROPERTIES_EXTENSION_NAME);
        vulkan12Features.pNext = &inspectionFeatures;
    }
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS) || defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
    VkPhysicalDeviceShaderQuadControlFeaturesKHR quadControl{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_QUAD_CONTROL_FEATURES_KHR};
    VkPhysicalDeviceShaderMaximalReconvergenceFeaturesKHR reconvergence{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_MAXIMAL_RECONVERGENCE_FEATURES_KHR};
    VkPhysicalDeviceShaderDemoteToHelperInvocationFeatures demote{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DEMOTE_TO_HELPER_INVOCATION_FEATURES};
    const auto hasExtension=[&](const char* name){return std::any_of(availableExtensions.begin(),availableExtensions.end(),[&](const auto& value){return std::strcmp(value.extensionName,name)==0;});};
    info_.fragmentQuadControl=false;
    if(hasExtension(VK_KHR_SHADER_QUAD_CONTROL_EXTENSION_NAME)&&hasExtension(VK_KHR_SHADER_MAXIMAL_RECONVERGENCE_EXTENSION_NAME)){
        quadControl.pNext=&reconvergence;reconvergence.pNext=&demote;VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};available.pNext=&quadControl;
        vkGetPhysicalDeviceFeatures2(info_.physicalDevice,&available);
        info_.fragmentQuadControl=!options.disableSurfaceRadianceReuse&&quadControl.shaderQuadControl&&reconvergence.shaderMaximalReconvergence&&demote.shaderDemoteToHelperInvocation;
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
        info_.fragmentQuadControl=quadControl.shaderQuadControl&&reconvergence.shaderMaximalReconvergence&&demote.shaderDemoteToHelperInvocation;
#endif
#if defined(AZURE_SURFACE_RADIANCE_DIAGNOSTICS) || defined(AZURE_SURFACE_RADIANCE_FRAME_SELECTION)
        info_.fragmentQuadControl&=supportedSampler.fragmentStoresAndAtomics==VK_TRUE;
        deviceFeatures.fragmentStoresAndAtomics=info_.fragmentQuadControl?VK_TRUE:VK_FALSE;
#endif
        if(info_.fragmentQuadControl){enabledExtensions.push_back(VK_KHR_SHADER_QUAD_CONTROL_EXTENSION_NAME);enabledExtensions.push_back(VK_KHR_SHADER_MAXIMAL_RECONVERGENCE_EXTENSION_NAME);
            demote.pNext=vulkan12Features.pNext;vulkan12Features.pNext=&quadControl;}
    }
#endif
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    deviceFeatures.fragmentStoresAndAtomics=supportedSampler.fragmentStoresAndAtomics;
#endif
    info_.fragmentStorageAtomics=deviceFeatures.fragmentStoresAndAtomics==VK_TRUE;
    auto exactDepthBias=azurerender::rhi::queryExactDepthBias(info_.physicalDevice);
    info_.exactDepthBiasEnabled=exactDepthBias.depthBiasExact==VK_TRUE;
    if(info_.exactDepthBiasEnabled){
        enabledExtensions.push_back(VK_EXT_DEPTH_BIAS_CONTROL_EXTENSION_NAME);
        exactDepthBias.pNext=vulkan12Features.pNext;vulkan12Features.pNext=&exactDepthBias;
    }
    VkPhysicalDeviceShaderFloatControls2FeaturesKHR floatControls{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT_CONTROLS_2_FEATURES_KHR};
    const bool floatControlsExtension = std::any_of(availableExtensions.begin(), availableExtensions.end(),
        [](const auto& extension) {
            return std::strcmp(extension.extensionName, VK_KHR_SHADER_FLOAT_CONTROLS_2_EXTENSION_NAME) == 0;
        });
    if (floatControlsExtension) {
        VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        available.pNext = &floatControls;
        vkGetPhysicalDeviceFeatures2(info_.physicalDevice, &available);
    }
    info_.shaderFloatControls2Enabled = floatControls.shaderFloatControls2 == VK_TRUE;
    if (info_.shaderFloatControls2Enabled) {
        enabledExtensions.push_back(VK_KHR_SHADER_FLOAT_CONTROLS_2_EXTENSION_NAME);
        floatControls.pNext = vulkan12Features.pNext;
        vulkan12Features.pNext = &floatControls;
    }
    VkPhysicalDeviceDynamicRenderingFeatures dynamicRendering{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
    VkPhysicalDeviceProperties dynamicProperties{};
    vkGetPhysicalDeviceProperties(info_.physicalDevice, &dynamicProperties);
    const bool dynamicCore = dynamicProperties.apiVersion >= VK_API_VERSION_1_3;
    const bool dynamicExtension = std::any_of(availableExtensions.begin(), availableExtensions.end(), [](const auto& ext) {
        return std::strcmp(ext.extensionName, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME) == 0;
    });
    if (dynamicCore || (dynamicProperties.apiVersion >= VK_API_VERSION_1_2 && dynamicExtension)) {
        VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        query.pNext = &dynamicRendering;
        vkGetPhysicalDeviceFeatures2(info_.physicalDevice, &query);
    }
    info_.dynamicRenderingEnabled = dynamicRendering.dynamicRendering == VK_TRUE;
    createInfo.pNext = &vulkan12Features;
    if (info_.dynamicRenderingEnabled) {
        if (!dynamicCore) enabledExtensions.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
        dynamicRendering.pNext = &vulkan12Features;
        createInfo.pNext = &dynamicRendering;
    }
    // This host negotiates Vulkan 1.3. Local read requires the extension even
    // when the adapter can expose it through a newer core API.
    VkPhysicalDeviceDynamicRenderingLocalReadFeaturesKHR localRead{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_LOCAL_READ_FEATURES_KHR};
    if (info_.dynamicRenderingEnabled && std::any_of(availableExtensions.begin(), availableExtensions.end(),
            [](const auto& ext) {
                return std::strcmp(ext.extensionName, VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME) == 0;
            })) {
        VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        query.pNext = &localRead;
        vkGetPhysicalDeviceFeatures2(info_.physicalDevice, &query);
    }
    info_.localReadEnabled = localRead.dynamicRenderingLocalRead == VK_TRUE;
    if (info_.localReadEnabled) {
        enabledExtensions.push_back(VK_KHR_DYNAMIC_RENDERING_LOCAL_READ_EXTENSION_NAME);
        localRead.pNext = &dynamicRendering;
        createInfo.pNext = &localRead;
    }
    PresentTimingFeatures presentFeatures;
    timing_.negotiate(info_.instance,info_.physicalDevice,surface_,availableExtensions,
                      enabledExtensions,createInfo,presentFeatures);
    createInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.pEnabledFeatures = &deviceFeatures;
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(enabledExtensions.size());
    createInfo.ppEnabledExtensionNames = enabledExtensions.data();

    VkDevice created = VK_NULL_HANDLE;
    vkCheck(vkCreateDevice(info_.physicalDevice, &createInfo, nullptr, &created), "vkCreateDevice");
    info_.device = created;
    info_.enabledFeatures = deviceFeatures;
    const auto inspectionQuery = inspectionEnabled
        ? reinterpret_cast<PFN_vkGetPipelineExecutablePropertiesKHR>(
            vkGetDeviceProcAddr(info_.device, "vkGetPipelineExecutablePropertiesKHR")) : nullptr;
    const auto statisticsQuery=inspectionEnabled&&options.pipelineStatistics
        ?reinterpret_cast<PFN_vkGetPipelineExecutableStatisticsKHR>(vkGetDeviceProcAddr(info_.device,"vkGetPipelineExecutableStatisticsKHR")):nullptr;
    pipelineInspection_ = std::make_unique<azurerender::rhi::PipelineInspection>(
        info_.device, inspectionSupported, !options.pipelineInspectionDisabled, inspectionQuery,
        azurerender::rhi::PipelineStatisticsOptions{options.pipelineStatistics,statisticsQuery});
    vkGetDeviceQueue(info_.device, *indices.graphics, 0, &info_.graphicsQueue);
    vkGetDeviceQueue(info_.device, *indices.present, 0, &info_.presentQueue);
    if (info_.computeQueueFamily != VK_QUEUE_FAMILY_IGNORED)
        vkGetDeviceQueue(info_.device, info_.computeQueueFamily, 0, &info_.computeQueue);
    const std::filesystem::path capabilityDirectory = options.captureDirectory.empty()
        ? std::filesystem::path("captures") : std::filesystem::u8path(options.captureDirectory);
    static_cast<void>(azurerender::writeGpuCapabilityReport(info_.physicalDevice,
        capabilityDirectory / "gpu_capabilities.json",
        {info_.bindlessTexturesSupported && !options.bindlessDisabled, false, false, false}));
}

DeviceSwapchainHost::QueueFamilyIndices DeviceSwapchainHost::findQueueFamilies(
    const VkPhysicalDevice device) const {
    QueueFamilyIndices indices;
    std::uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

    for (std::uint32_t index = 0; index < queueFamilyCount; ++index) {
        if ((queueFamilies[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0U) {
            indices.graphics = index;
            if (!usesWindowSurface()) {
                indices.present = index;
                break;
            }
        }
        if (!usesWindowSurface()) continue;
        VkBool32 presentSupport = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(device, index, surface_, &presentSupport);
        if (presentSupport == VK_TRUE) {
            indices.present = index;
        }
        if (indices.complete()) {
            break;
        }
    }
    return indices;
}

DeviceSwapchainHost::SwapchainSupport DeviceSwapchainHost::querySwapchainSupport(
    const VkPhysicalDevice device) const {
    SwapchainSupport support;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, surface_, &support.capabilities);

    std::uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface_, &formatCount, nullptr);
    support.formats.resize(formatCount);
    if (formatCount > 0) {
        vkGetPhysicalDeviceSurfaceFormatsKHR(
            device, surface_, &formatCount, support.formats.data());
    }

    std::uint32_t presentModeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface_, &presentModeCount, nullptr);
    support.presentModes.resize(presentModeCount);
    if (presentModeCount > 0) {
        vkGetPhysicalDeviceSurfacePresentModesKHR(
            device, surface_, &presentModeCount, support.presentModes.data());
    }
    return support;
}

bool DeviceSwapchainHost::isDeviceSuitable(const VkPhysicalDevice device) const {
    const QueueFamilyIndices indices = findQueueFamilies(device);
    if (!usesWindowSurface()) {
        VkFormatProperties format{};
        vkGetPhysicalDeviceFormatProperties(device, VK_FORMAT_B8G8R8A8_SRGB, &format);
        constexpr auto outputFeatures = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
        return indices.complete() && (format.optimalTilingFeatures & outputFeatures) == outputFeatures;
    }
    const bool extensionsSupported = checkDeviceExtensionSupport(device);
    bool swapchainAdequate = false;
    if (extensionsSupported) {
        const SwapchainSupport support = querySwapchainSupport(device);
        swapchainAdequate = !support.formats.empty() && !support.presentModes.empty();
    }
    return indices.complete() && extensionsSupported && swapchainAdequate;
}

bool DeviceSwapchainHost::checkDeviceExtensionSupport(const VkPhysicalDevice device) const {
    std::uint32_t extensionCount = 0;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr);
    std::vector<VkExtensionProperties> available(extensionCount);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, available.data());
    std::set<std::string> required(kDeviceExtensions.begin(), kDeviceExtensions.end());
    for (const auto& extension : available) {
        required.erase(extension.extensionName);
    }
    return required.empty();
}

bool DeviceSwapchainHost::checkValidationLayerSupport() const {
    std::uint32_t layerCount = 0;
    vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
    std::vector<VkLayerProperties> available(layerCount);
    vkEnumerateInstanceLayerProperties(&layerCount, available.data());

    return std::all_of(
        kValidationLayers.begin(),
        kValidationLayers.end(),
        [&available](const char* requiredLayer) {
            return std::any_of(
                available.begin(),
                available.end(),
                [requiredLayer](const VkLayerProperties& layer) {
                    return std::strcmp(requiredLayer, layer.layerName) == 0;
                });
        });
}

std::vector<const char*> DeviceSwapchainHost::requiredInstanceExtensions(HostFrontend& frontend) const {
    std::vector<const char*> extensions =
        frontend.requiredVulkanExtensions();
    if (kEnableValidation) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    return extensions;
}

VKAPI_ATTR VkBool32 VKAPI_CALL DeviceSwapchainHost::debugCallback(
    const VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
    void*) {
    const char* prefix = severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
        ? "validation error"
        : "validation warning";
    azurerender::RuntimeDiagnostics::instance().log(
        severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
            ? azurerender::DiagnosticLevel::Error
            : azurerender::DiagnosticLevel::Warning,
        "validation",
        azurerender::DiagnosticCode::VulkanInitialization,
        std::string("[") + prefix + "] " + callbackData->pMessage);
    return VK_FALSE;
}

void DeviceSwapchainHost::populateDebugMessengerCreateInfo(
    VkDebugUtilsMessengerCreateInfoEXT& createInfo) {
    createInfo = {VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    createInfo.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
        | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    createInfo.messageType =
        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
        | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    createInfo.pfnUserCallback = debugCallback;
}

} // namespace azurerender
