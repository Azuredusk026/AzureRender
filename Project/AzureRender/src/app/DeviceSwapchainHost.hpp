#pragma once

#include "rhi/GpuAllocator.hpp"
#include "render/RenderDeviceContext.hpp"
#include "app/SwapchainTiming.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {
class HostFrontend;
namespace rhi { class PipelineInspection; }

// Only the synchronization operations are indirect. Tests can drive the
// same acquisition, submission and presentation code without a Vulkan device.
struct FrameSyncDispatch {
    PFN_vkCreateFence createFence = vkCreateFence;
    PFN_vkDestroyFence destroyFence = vkDestroyFence;
    PFN_vkCreateSemaphore createSemaphore = vkCreateSemaphore;
    PFN_vkDestroySemaphore destroySemaphore = vkDestroySemaphore;
    PFN_vkWaitForFences wait = vkWaitForFences;
    PFN_vkResetFences reset = vkResetFences;
    PFN_vkAcquireNextImageKHR acquire = vkAcquireNextImageKHR;
    PFN_vkQueuePresentKHR present = vkQueuePresentKHR;
};

class FrameSynchronization final {
public:
    explicit FrameSynchronization(FrameSyncDispatch dispatch = {}) : api_(dispatch) {}
    FrameSynchronization(const FrameSynchronization&) = delete;
    FrameSynchronization& operator=(const FrameSynchronization&) = delete;
    ~FrameSynchronization() { close(); }

    void initialize(VkDevice device, std::size_t slots, bool windowed);
    void attach(VkSwapchainKHR swapchain, std::size_t imageCount);
    void detach() noexcept;
    void close() noexcept;

    std::size_t slot() const noexcept { return slot_; }
    VkFence fence() const { return fences_.at(slot_); }
    void wait(const char* operation = "vkWaitForFences") const;
    void waitSlot(std::size_t slot, const char* operation) const;
    void waitAll() const;
    VkResult acquire(std::uint32_t& image) const;
    void prepareSubmit(VkSubmitInfo& submitInfo, std::uint32_t image) const;
    VkResult present(VkQueue queue, std::uint32_t image,const void* next=nullptr) const;
    void advance();

private:
    FrameSyncDispatch api_;
    VkDevice device_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    std::size_t slot_ = 0;
    std::vector<VkFence> fences_;
    std::vector<VkSemaphore> available_; // Per frame slot.
    std::vector<VkSemaphore> finished_;  // Per window image.
};

struct DeviceOptions {
    bool gpuTimingEnabled = false;
    bool presentTimingEnabled = false;
    bool bindlessDisabled = false;
    bool disableSurfaceRadianceReuse = false;
    bool pipelineInspectionDisabled = false;
    bool pipelineStatistics = false;
    std::string captureDirectory;
};

struct DeviceInfo {
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue computeQueue = VK_NULL_HANDLE;
    std::uint32_t computeQueueFamily = VK_QUEUE_FAMILY_IGNORED;
    VkQueue presentQueue = VK_NULL_HANDLE;
    std::uint32_t graphicsQueueFamily = 0;
    double timestampPeriodNanoseconds = 0.0;
    std::uint32_t timestampValidBits = 0;
    // max(minUniformBufferOffsetAlignment, nonCoherentAtomSize) of the picked
    // device; every upload ring slice honors it.
    VkDeviceSize uploadRingAlignment = 1;
    bool hdrSceneColorFormatSupported = false;
    bool rgba16fStorageImageSupported = false;
    bool computeShaderSupported = false;
    bool indirectFirstInstanceSupported = false;
    bool multiDrawIndirectSupported = false;
    bool bindlessTexturesSupported = false;
    bool dynamicRenderingEnabled = false;
    bool localReadEnabled = false;
    bool fragmentPrimitiveIdentity = false;
    bool fragmentStorageAtomics = false;
    bool fragmentQuadControl = false;
    bool exactDepthBiasEnabled=false;
    bool shaderFloatControls2Enabled = false;
    std::string selectedGpuName;
    std::uint32_t presentQueueFamily = VK_QUEUE_FAMILY_IGNORED;
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceFeatures enabledFeatures{};
};

struct PresentationOutput {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
};

// The frontend outlives the instance. Output handles expire on releaseOutput;
// the device, allocator and frame slots survive output recreation.
class DeviceSwapchainHost final {
public:
    static constexpr VkFormat kHdrSceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    explicit DeviceSwapchainHost(FrameSyncDispatch dispatch = {});
    ~DeviceSwapchainHost();
    DeviceSwapchainHost(const DeviceSwapchainHost&) = delete;
    DeviceSwapchainHost& operator=(const DeviceSwapchainHost&) = delete;

    void open(HostFrontend& frontend, const DeviceOptions& options, std::size_t slots);
    void createOutput(HostFrontend& frontend, bool synchronized);
    void releaseOutput() noexcept;
    void close() noexcept;

    const DeviceInfo& info() const noexcept { return info_; }
    RenderDeviceContext renderDevice(rhi::IRhi&, RecordingWorkerPool* workers) &;
    const PresentationOutput& output() const noexcept { return output_; }
    bool usesWindowSurface() const noexcept { return surface_ != VK_NULL_HANDLE; }
    VkSurfaceKHR surface() const noexcept { return surface_; }
    VkImageLayout presentationOutputLayout() const;
    rhi::GpuAllocator& allocator() noexcept { return gpuAllocator_; }
    const rhi::GpuAllocator& allocator() const noexcept { return gpuAllocator_; }
    rhi::PipelineInspection* inspection() const noexcept { return pipelineInspection_.get(); }
    SwapchainTiming& timing() noexcept { return timing_; }
    const SwapchainTiming& timing() const noexcept { return timing_; }
    FrameSynchronization& sync() noexcept { return sync_; }
    const FrameSynchronization& sync() const noexcept { return sync_; }

private:
    DeviceInfo info_;
    PresentationOutput output_;
    VkDebugUtilsMessengerEXT debugMessenger_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    rhi::GpuAllocator gpuAllocator_;
    std::unique_ptr<rhi::PipelineInspection> pipelineInspection_;
    std::vector<rhi::GpuImage> offscreenOutputImages_;
    std::size_t slots_ = 0;
    FrameSynchronization sync_;
    SwapchainTiming timing_;

#if defined(AZURERENDER_ENABLE_VALIDATION)
    static constexpr bool kEnableValidation = true;
#else
    static constexpr bool kEnableValidation = false;
#endif

    struct QueueFamilyIndices {
        std::optional<std::uint32_t> graphics;
        std::optional<std::uint32_t> present;

        [[nodiscard]] bool complete() const {
            return graphics.has_value() && present.has_value();
        }
    };

    struct SwapchainSupport {
        VkSurfaceCapabilitiesKHR capabilities{};
        std::vector<VkSurfaceFormatKHR> formats;
        std::vector<VkPresentModeKHR> presentModes;
    };

    void createInstance(HostFrontend& frontend);
    void setupDebugMessenger();
    void pickPhysicalDevice(const DeviceOptions& options);
    void createLogicalDevice(const DeviceOptions& options);
    void createSwapchain(HostFrontend& frontend, bool synchronized);
    void createOffscreenOutput(HostFrontend& frontend);
    void createImageViews();
    [[nodiscard]] QueueFamilyIndices findQueueFamilies(VkPhysicalDevice device) const;
    [[nodiscard]] SwapchainSupport querySwapchainSupport(VkPhysicalDevice device) const;
    [[nodiscard]] bool isDeviceSuitable(VkPhysicalDevice device) const;
    [[nodiscard]] bool checkDeviceExtensionSupport(VkPhysicalDevice device) const;
    [[nodiscard]] bool checkValidationLayerSupport() const;
    [[nodiscard]] std::vector<const char*> requiredInstanceExtensions(HostFrontend& frontend) const;

    [[nodiscard]] static VkSurfaceFormatKHR chooseSurfaceFormat(
        const std::vector<VkSurfaceFormatKHR>& formats);
    [[nodiscard]] static VkPresentModeKHR choosePresentMode(
        const std::vector<VkPresentModeKHR>& presentModes, bool synchronized);
    [[nodiscard]] VkExtent2D chooseExtent(const VkSurfaceCapabilitiesKHR& capabilities, HostFrontend& frontend) const;
    static VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
        VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT type,
        const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
        void* userData);
    static void populateDebugMessengerCreateInfo(VkDebugUtilsMessengerCreateInfoEXT& createInfo);
};

} // namespace azurerender
