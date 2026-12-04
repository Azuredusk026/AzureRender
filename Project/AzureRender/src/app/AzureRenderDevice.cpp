#include "app/AzureRenderApp.hpp"
#include "app/AzureRenderInternal.hpp"
#include "rhi/QueueOwnership.hpp"
#include "rhi/VulkanDepthBias.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "rhi/VulkanPipelineCache.hpp"
#include "diagnostics/GpuCapabilityReport.hpp"
#include "platform/GlfwFrontend.hpp"
#include "render/RenderContext.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include <algorithm>
#include <iostream>
#include <set>
using namespace azurerender::internal;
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

}

void AzureRenderApp::createInstance() {
    if (kEnableValidation && !checkValidationLayerSupport()) {
        throw std::runtime_error("VK_LAYER_KHRONOS_validation is unavailable");
    }

    VkApplicationInfo applicationInfo{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    applicationInfo.pApplicationName = "AzureRender";
    applicationInfo.applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    applicationInfo.pEngineName = "AzureRender";
    applicationInfo.engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0);
    applicationInfo.apiVersion = VK_API_VERSION_1_3;

    const auto extensions = requiredInstanceExtensions();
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

    vkCheck(vkCreateInstance(&createInfo, nullptr, &instance_), "vkCreateInstance");
}

void AzureRenderApp::setupDebugMessenger() {
    if (!kEnableValidation) {
        return;
    }

    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    populateDebugMessengerCreateInfo(createInfo);
    vkCheck(
        createDebugUtilsMessenger(instance_, &createInfo, &debugMessenger_),
        "vkCreateDebugUtilsMessengerEXT");
}

void AzureRenderApp::createSurface() {
    surface_ = frontend_->createSurface(instance_);
}

void AzureRenderApp::pickPhysicalDevice() {
    std::uint32_t deviceCount = 0;
    vkCheck(vkEnumeratePhysicalDevices(instance_, &deviceCount, nullptr), "vkEnumeratePhysicalDevices");
    if (deviceCount == 0) {
        throw std::runtime_error("No Vulkan-capable GPU was found");
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkCheck(
        vkEnumeratePhysicalDevices(instance_, &deviceCount, devices.data()),
        "vkEnumeratePhysicalDevices");

    for (const auto device : devices) {
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(device, &properties);
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU
            && isDeviceSuitable(device)) {
            physicalDevice_ = device;
            break;
        }
    }
    if (physicalDevice_ == VK_NULL_HANDLE) {
        const auto iterator = std::find_if(
            devices.begin(),
            devices.end(),
            [this](const VkPhysicalDevice device) { return isDeviceSuitable(device); });
        if (iterator != devices.end()) {
            physicalDevice_ = *iterator;
        }
    }
    if (physicalDevice_ == VK_NULL_HANDLE) {
        throw std::runtime_error(usesWindowSurface()
            ? "No GPU supports the required graphics/present queues and swapchain"
            : "No GPU supports the required graphics queue");
    }

    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &properties);
    selectedGpuName_ = properties.deviceName;
    uploadRingAlignment_ = std::max<VkDeviceSize>(
        properties.limits.minUniformBufferOffsetAlignment,
        properties.limits.nonCoherentAtomSize);
    VkPhysicalDeviceVulkan12Features vulkan12Features{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceFeatures2 features2{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    features2.pNext = &vulkan12Features;
    vkGetPhysicalDeviceFeatures2(physicalDevice_, &features2);
    indirectFirstInstanceSupported_ = features2.features.drawIndirectFirstInstance == VK_TRUE;
    multiDrawIndirectSupported_ = features2.features.multiDrawIndirect == VK_TRUE;
    computeShaderSupported_ = false;
    bindlessTexturesSupported_ =
        vulkan12Features.runtimeDescriptorArray == VK_TRUE
        && vulkan12Features.shaderSampledImageArrayNonUniformIndexing
            == VK_TRUE;
    timestampPeriodNanoseconds_ = properties.limits.timestampPeriod;
    const QueueFamilyIndices queueIndices =
        findQueueFamilies(physicalDevice_);
    std::uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(
        physicalDevice_,
        &queueFamilyCount,
        nullptr);
    std::vector<VkQueueFamilyProperties> queueProperties(
        queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(
        physicalDevice_,
        &queueFamilyCount,
        queueProperties.data());
    timestampValidBits_ =
        queueProperties.at(*queueIndices.graphics).timestampValidBits;
    computeShaderSupported_ =
        (queueProperties.at(*queueIndices.graphics).queueFlags
         & VK_QUEUE_COMPUTE_BIT) != 0;
    VkFormatProperties hdrSceneColorProperties{};
    vkGetPhysicalDeviceFormatProperties(
        physicalDevice_,
        kHdrSceneColorFormat,
        &hdrSceneColorProperties);
    constexpr VkFormatFeatureFlags kRequiredHdrSceneColorFeatures =
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT
        | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT
        | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    hdrSceneColorFormatSupported_ =
        (hdrSceneColorProperties.optimalTilingFeatures
         & kRequiredHdrSceneColorFeatures)
        == kRequiredHdrSceneColorFeatures;
    rgba16fStorageImageSupported_ =
        (hdrSceneColorProperties.optimalTilingFeatures
         & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)
        == VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT;
    if (runOptions_.gpuTimingEnabled && timestampValidBits_ == 0) {
        throw std::runtime_error(
            "Selected graphics queue does not support timestamp queries");
    }
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu", "Selected GPU: " + selectedGpuName_);
    azurerender::RuntimeDiagnostics::instance().print(
        "gpu",
        "HDR scene color candidate: VK_FORMAT_R16G16B16A16_SFLOAT ("
            + std::string(hdrSceneColorFormatSupported_ ? "supported" : "unsupported")
            + ")");
    if (!hdrSceneColorFormatSupported_) {
        throw std::runtime_error(
            "Selected GPU does not support the required RGBA16F sampled, "
            "color-attachment, and color-blend features");
    }
    if (runOptions_.gpuTimingEnabled) {
        azurerender::RuntimeDiagnostics::instance().print(
            "gpu",
            "GPU timing: enabled, timestamp period "
                + std::to_string(timestampPeriodNanoseconds_) + " ns, "
                + std::to_string(timestampValidBits_) + " valid bits");
    }
}

void AzureRenderApp::createLogicalDevice() {
    const QueueFamilyIndices indices = findQueueFamilies(physicalDevice_);
    graphicsQueueFamily_ = *indices.graphics;
    std::uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice_, &familyCount, families.data());
    families.resize(familyCount);
    computeQueueFamily_ = azurerender::rhi::dedicatedComputeFamily(families, graphicsQueueFamily_);
    std::set uniqueFamilies = {*indices.graphics, *indices.present};
    if (computeQueueFamily_ != VK_QUEUE_FAMILY_IGNORED) uniqueFamilies.insert(computeQueueFamily_);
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
    VkPhysicalDeviceFeatures supportedSampler{};vkGetPhysicalDeviceFeatures(physicalDevice_,&supportedSampler);
    deviceFeatures.samplerAnisotropy=supportedSampler.samplerAnisotropy;
    deviceFeatures.sampleRateShading=supportedSampler.sampleRateShading;
#if defined(AZURE_SURFACE_RADIANCE_PROGRAMS) || defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    fragmentPrimitiveIdentity_=supportedSampler.geometryShader==VK_TRUE;
    deviceFeatures.geometryShader=fragmentPrimitiveIdentity_?VK_TRUE:VK_FALSE;
#else
    VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
    VkPhysicalDeviceProperties2 radianceProperties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    radianceProperties.pNext = &subgroup;
    vkGetPhysicalDeviceProperties2(physicalDevice_, &radianceProperties);
    fragmentPrimitiveIdentity_ = !runOptions_.qaDisableSurfaceRadianceReuse
        && azurerender::OpaqueRadianceCache::supportsShaders(subgroup,
            supportedSampler.geometryShader == VK_TRUE, supportedSampler.fragmentStoresAndAtomics == VK_TRUE);
    deviceFeatures.geometryShader = fragmentPrimitiveIdentity_ ? VK_TRUE : VK_FALSE;
    deviceFeatures.fragmentStoresAndAtomics = deviceFeatures.geometryShader;
#endif
    deviceFeatures.drawIndirectFirstInstance = indirectFirstInstanceSupported_ ? VK_TRUE : VK_FALSE;
    deviceFeatures.multiDrawIndirect = multiDrawIndirectSupported_ ? VK_TRUE : VK_FALSE;
    VkPhysicalDeviceVulkan12Features vulkan12Features{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    if (bindlessTexturesSupported_ && !runOptions_.bindlessDisabled) {
        vulkan12Features.runtimeDescriptorArray = VK_TRUE;
        vulkan12Features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    }
    VkDeviceCreateInfo createInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    std::uint32_t extensionCount = 0;
    vkCheck(vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &extensionCount, nullptr),
            "vkEnumerateDeviceExtensionProperties(inspection count)");
    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    vkCheck(vkEnumerateDeviceExtensionProperties(physicalDevice_, nullptr, &extensionCount, availableExtensions.data()),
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
        vkGetPhysicalDeviceFeatures2(physicalDevice_, &available);
    }
    const bool inspectionSupported = inspectionExtension && inspectionFeatures.pipelineExecutableInfo == VK_TRUE;
    const bool inspectionEnabled = inspectionSupported && !runOptions_.pipelineInspectionDisabled;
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
    fragmentQuadControl_=false;
    if(hasExtension(VK_KHR_SHADER_QUAD_CONTROL_EXTENSION_NAME)&&hasExtension(VK_KHR_SHADER_MAXIMAL_RECONVERGENCE_EXTENSION_NAME)){
        quadControl.pNext=&reconvergence;reconvergence.pNext=&demote;VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};available.pNext=&quadControl;
        vkGetPhysicalDeviceFeatures2(physicalDevice_,&available);
        fragmentQuadControl_=!runOptions_.qaDisableSurfaceRadianceReuse&&quadControl.shaderQuadControl&&reconvergence.shaderMaximalReconvergence&&demote.shaderDemoteToHelperInvocation;
#if defined(AZURE_COMPUTED_MATERIAL_VIEW_PROGRAMS)
        fragmentQuadControl_=quadControl.shaderQuadControl&&reconvergence.shaderMaximalReconvergence&&demote.shaderDemoteToHelperInvocation;
#endif
#if defined(AZURE_SURFACE_RADIANCE_DIAGNOSTICS) || defined(AZURE_SURFACE_RADIANCE_FRAME_SELECTION)
        fragmentQuadControl_&=supportedSampler.fragmentStoresAndAtomics==VK_TRUE;
        deviceFeatures.fragmentStoresAndAtomics=fragmentQuadControl_?VK_TRUE:VK_FALSE;
#endif
        if(fragmentQuadControl_){enabledExtensions.push_back(VK_KHR_SHADER_QUAD_CONTROL_EXTENSION_NAME);enabledExtensions.push_back(VK_KHR_SHADER_MAXIMAL_RECONVERGENCE_EXTENSION_NAME);
            demote.pNext=vulkan12Features.pNext;vulkan12Features.pNext=&quadControl;}
    }
#endif
#if defined(AZURE_SHADOW_HISTORY_PROGRAMS)
    deviceFeatures.fragmentStoresAndAtomics=supportedSampler.fragmentStoresAndAtomics;
#endif
    fragmentStorageAtomics_=deviceFeatures.fragmentStoresAndAtomics==VK_TRUE;
    auto exactDepthBias=azurerender::rhi::queryExactDepthBias(physicalDevice_);
    exactDepthBiasEnabled_=exactDepthBias.depthBiasExact==VK_TRUE;
    if(exactDepthBiasEnabled_){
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
        vkGetPhysicalDeviceFeatures2(physicalDevice_, &available);
    }
    shaderFloatControls2Enabled_ = floatControls.shaderFloatControls2 == VK_TRUE;
    if (shaderFloatControls2Enabled_) {
        enabledExtensions.push_back(VK_KHR_SHADER_FLOAT_CONTROLS_2_EXTENSION_NAME);
        floatControls.pNext = vulkan12Features.pNext;
        vulkan12Features.pNext = &floatControls;
    }
    VkPhysicalDeviceDynamicRenderingFeatures dynamicRendering{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
    VkPhysicalDeviceProperties dynamicProperties{};
    vkGetPhysicalDeviceProperties(physicalDevice_, &dynamicProperties);
    const bool dynamicCore = dynamicProperties.apiVersion >= VK_API_VERSION_1_3;
    const bool dynamicExtension = std::any_of(availableExtensions.begin(), availableExtensions.end(), [](const auto& ext) {
        return std::strcmp(ext.extensionName, VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME) == 0;
    });
    if (dynamicCore || (dynamicProperties.apiVersion >= VK_API_VERSION_1_2 && dynamicExtension)) {
        VkPhysicalDeviceFeatures2 query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        query.pNext = &dynamicRendering;
        vkGetPhysicalDeviceFeatures2(physicalDevice_, &query);
    }
    dynamicRenderingEnabled_ = dynamicRendering.dynamicRendering == VK_TRUE;
    createInfo.pNext = &vulkan12Features;
    if (dynamicRenderingEnabled_) {
        if (!dynamicCore) enabledExtensions.push_back(VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME);
        dynamicRendering.pNext = &vulkan12Features;
        createInfo.pNext = &dynamicRendering;
    }
    createInfo.queueCreateInfoCount = static_cast<std::uint32_t>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.pEnabledFeatures = &deviceFeatures;
    createInfo.enabledExtensionCount = static_cast<std::uint32_t>(enabledExtensions.size());
    createInfo.ppEnabledExtensionNames = enabledExtensions.data();

    vkCheck(vkCreateDevice(physicalDevice_, &createInfo, nullptr, &device_), "vkCreateDevice");
    const auto inspectionQuery = inspectionEnabled
        ? reinterpret_cast<PFN_vkGetPipelineExecutablePropertiesKHR>(
            vkGetDeviceProcAddr(device_, "vkGetPipelineExecutablePropertiesKHR")) : nullptr;
    const auto statisticsQuery=inspectionEnabled&&runOptions_.pipelineStatistics
        ?reinterpret_cast<PFN_vkGetPipelineExecutableStatisticsKHR>(vkGetDeviceProcAddr(device_,"vkGetPipelineExecutableStatisticsKHR")):nullptr;
    pipelineInspection_ = std::make_unique<azurerender::rhi::PipelineInspection>(
        device_, inspectionSupported, !runOptions_.pipelineInspectionDisabled, inspectionQuery,
        azurerender::rhi::PipelineStatisticsOptions{runOptions_.pipelineStatistics,statisticsQuery});
    vkGetDeviceQueue(device_, *indices.graphics, 0, &graphicsQueue_);
    vkGetDeviceQueue(device_, *indices.present, 0, &presentQueue_);
    if (computeQueueFamily_ != VK_QUEUE_FAMILY_IGNORED)
        vkGetDeviceQueue(device_, computeQueueFamily_, 0, &computeQueue_);
    const std::filesystem::path capabilityDirectory = runOptions_.captureDirectory.empty()
        ? std::filesystem::path("captures") : std::filesystem::u8path(runOptions_.captureDirectory);
    static_cast<void>(azurerender::writeGpuCapabilityReport(physicalDevice_,
        capabilityDirectory / "gpu_capabilities.json",
        {bindlessTexturesSupported_ && !runOptions_.bindlessDisabled, false, false, false}));
}

VkImageLayout AzureRenderApp::presentationOutputLayout() const {
    return usesWindowSurface() ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

void AzureRenderApp::createOffscreenOutput() {
    const auto [width, height] = frontend_->framebufferSize();
    swapchainExtent_ = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    swapchainFormat_ = VK_FORMAT_B8G8R8A8_SRGB;
    offscreenOutputImages_.resize(kMaxFramesInFlight);
    swapchainImages_.resize(kMaxFramesInFlight);
    for (std::size_t frame = 0; frame < kMaxFramesInFlight; ++frame) {
        auto& image = offscreenOutputImages_[frame];
        image = gpuAllocator_.createImage2D(swapchainExtent_.width, swapchainExtent_.height,
            swapchainFormat_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        swapchainImages_[frame] = image.image;
    }
    renderExtent_ = swapchainExtent_;
    updateSceneRenderExtent();
}

void AzureRenderApp::createSwapchain() {
    if (!usesWindowSurface()) {
        createOffscreenOutput();
        return;
    }
    const SwapchainSupport support = querySwapchainSupport(physicalDevice_);
    const VkSurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(support.formats);
    const bool synchronized = effectiveVsync();
    const VkPresentModeKHR presentMode = choosePresentMode(support.presentModes, synchronized);
    frontend_->updatePresentationSync(synchronized);
    selectedPresentMode_ = presentMode;
    const VkExtent2D extent = chooseExtent(support.capabilities);

    std::uint32_t imageCount = support.capabilities.minImageCount + 1;
    if (support.capabilities.maxImageCount > 0) {
        imageCount = std::min(imageCount, support.capabilities.maxImageCount);
    }

    VkSwapchainCreateInfoKHR createInfo{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    createInfo.surface = surface_;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = surfaceFormat.format;
    createInfo.imageColorSpace = surfaceFormat.colorSpace;
    createInfo.imageExtent = extent;
    createInfo.imageArrayLayers = 1;
    if ((support.capabilities.supportedUsageFlags
         & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) == 0) {
        throw std::runtime_error(
            "Surface swapchain images do not support screenshot transfer source");
    }
    createInfo.imageUsage =
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    const QueueFamilyIndices indices = findQueueFamilies(physicalDevice_);
    const std::array queueFamilies = {*indices.graphics, *indices.present};
    if (indices.graphics != indices.present) {
        createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        createInfo.queueFamilyIndexCount = static_cast<std::uint32_t>(queueFamilies.size());
        createInfo.pQueueFamilyIndices = queueFamilies.data();
    } else {
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    createInfo.preTransform = support.capabilities.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = presentMode;
    createInfo.clipped = VK_TRUE;

    vkCheck(vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapchain_), "vkCreateSwapchainKHR");
    vkCheck(
        vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, nullptr),
        "vkGetSwapchainImagesKHR");
    swapchainImages_.resize(imageCount);
    vkCheck(
        vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, swapchainImages_.data()),
        "vkGetSwapchainImagesKHR");

    swapchainFormat_ = surfaceFormat.format;
    swapchainExtent_ = extent;
    if (editorUiEnabled_
        && requestedEditorViewportExtent_.width > 0
        && requestedEditorViewportExtent_.height > 0) {
        renderExtent_.width = std::clamp(
            requestedEditorViewportExtent_.width,
            std::min(64U, extent.width),
            extent.width);
        renderExtent_.height = std::clamp(
            requestedEditorViewportExtent_.height,
            std::min(64U, extent.height),
            extent.height);
    } else {
        renderExtent_ = extent;
    }
    updateSceneRenderExtent();
    if (editorUiEnabled_) {
        azurerender::RuntimeDiagnostics::instance().print(
            "editor",
            "Editor viewport render extent: "
                + std::to_string(renderExtent_.width) + 'x'
                + std::to_string(renderExtent_.height));
    }
}

void AzureRenderApp::createSwapchainSemaphores() {
    if (!usesWindowSurface()) return;
    renderFinishedSemaphores_.resize(swapchainImages_.size());
    VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto& semaphore : renderFinishedSemaphores_) {
        vkCheck(
            vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &semaphore),
            "vkCreateSemaphore(render finished)");
    }
}

void AzureRenderApp::createCommandPool() {
    const QueueFamilyIndices indices = findQueueFamilies(physicalDevice_);
    VkCommandPoolCreateInfo createInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    createInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    createInfo.queueFamilyIndex = *indices.graphics;
    vkCheck(vkCreateCommandPool(device_, &createInfo, nullptr, &commandPool_), "vkCreateCommandPool");
    workerCommandPools_ = std::make_unique<azurerender::rhi::WorkerCommandPools>(
        device_, *indices.graphics, kMaxFramesInFlight, recordingWorkers_.recordingThreadCount());
}

void AzureRenderApp::createCommandBuffers() {
    commandBuffers_.resize(kMaxFramesInFlight);
    VkCommandBufferAllocateInfo allocateInfo{
        VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateInfo.commandPool = commandPool_;
    allocateInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateInfo.commandBufferCount = static_cast<std::uint32_t>(commandBuffers_.size());
    vkCheck(
        vkAllocateCommandBuffers(device_, &allocateInfo, commandBuffers_.data()),
        "vkAllocateCommandBuffers");
}

void AzureRenderApp::createSyncObjects() {
    if (usesWindowSurface()) imageAvailableSemaphores_.resize(kMaxFramesInFlight);
    inFlightFences_.resize(kMaxFramesInFlight);

    VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (std::size_t index = 0; index < kMaxFramesInFlight; ++index) {
        if (usesWindowSurface()) {
            vkCheck(vkCreateSemaphore(device_, &semaphoreInfo, nullptr, &imageAvailableSemaphores_[index]),
                    "vkCreateSemaphore");
        }
        vkCheck(
            vkCreateFence(device_, &fenceInfo, nullptr, &inFlightFences_[index]),
            "vkCreateFence");
    }
}

void AzureRenderApp::createTimestampQueryPools() {
    if (!runOptions_.gpuTimingEnabled) {
        return;
    }
    timestampQueryPools_.resize(kMaxFramesInFlight);
    VkQueryPoolCreateInfo createInfo{
        VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    createInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    createInfo.queryCount = kTimestampQueryCount+(runOptions_.gpuPassTimingEnabled?2*kMaximumTimedPasses:0);
    for (VkQueryPool& pool : timestampQueryPools_) {
        vkCheck(
            vkCreateQueryPool(device_, &createInfo, nullptr, &pool),
            "vkCreateQueryPool(timestamp)");
    }
}
