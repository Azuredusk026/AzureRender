#include "app/DeviceSwapchainHost.hpp"
#include "platform/HostFrontend.hpp"
#include "rhi/PresentationPolicy.hpp"
#include "rhi/Rhi.hpp"
#include "rhi/VulkanResult.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace azurerender {
using rhi::vkCheck;

RenderDeviceContext DeviceSwapchainHost::renderDevice(rhi::IRhi& backend, RecordingWorkerPool* workers) & {
    if (!info_.device || !slots_ || &backend.allocator() != &gpuAllocator_)
        throw std::logic_error("A render device requires its active allocator and frame slots");
    RenderDeviceContext result;
    result.device = info_.device;
    result.physicalDevice = info_.physicalDevice;
    result.graphicsQueueFamily = info_.graphicsQueueFamily;
    result.rhi = &backend;
    result.allocator = &gpuAllocator_;
    result.preparationWorkers = workers;
    result.maxFramesInFlight = static_cast<std::uint32_t>(slots_);
    result.descriptorLimits = info_.properties.limits;
    result.maxDrawIndirectCount = result.descriptorLimits.maxDrawIndirectCount;
    result.bindlessTextures = info_.bindlessTexturesSupported;
    result.rgba16fStorageImage = info_.rgba16fStorageImageSupported;
    result.computeShaders = info_.computeShaderSupported;
    result.multiDrawIndirect = info_.multiDrawIndirectSupported;
    result.fragmentPrimitiveIdentity = info_.fragmentPrimitiveIdentity;
    result.fragmentStorageAtomics = info_.fragmentStorageAtomics;
    result.fragmentQuadControl = info_.fragmentQuadControl;
    result.localReadEnabled = info_.localReadEnabled;
    return result;
}

void FrameSynchronization::initialize(VkDevice device, std::size_t slots, bool windowed) {
    if (!device || device_ || !slots || slots > UINT32_MAX)
        throw std::logic_error("Invalid frame slot configuration");
    device_ = device;
    try {
        fences_.reserve(slots);
        if (windowed) available_.reserve(slots);
        VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (std::size_t index = 0; index < slots; ++index) {
            if (windowed) {
                VkSemaphore available = VK_NULL_HANDLE;
                vkCheck(api_.createSemaphore(device_, &semaphoreInfo, nullptr, &available),
                        "vkCreateSemaphore(image available)");
                available_.push_back(available);
            }
            VkFence fence = VK_NULL_HANDLE;
            vkCheck(api_.createFence(device_, &fenceInfo, nullptr, &fence), "vkCreateFence");
            fences_.push_back(fence);
        }
    } catch (...) {
        close();
        throw;
    }
}

void FrameSynchronization::attach(VkSwapchainKHR swapchain, std::size_t imageCount) {
    if (!swapchain || swapchain_ || !imageCount || available_.empty())
        throw std::logic_error("Invalid swapchain synchronization");
    finished_.reserve(imageCount);
    VkSemaphoreCreateInfo semaphoreInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    try {
        for (std::size_t i = 0; i < imageCount; ++i) {
            VkSemaphore semaphore = VK_NULL_HANDLE;
            vkCheck(api_.createSemaphore(device_, &semaphoreInfo, nullptr, &semaphore),
                    "vkCreateSemaphore(render finished)");
            finished_.push_back(semaphore);
        }
        swapchain_ = swapchain;
    } catch (...) {
        detach();
        throw;
    }
}

void FrameSynchronization::detach() noexcept {
    for (auto semaphore : finished_) api_.destroySemaphore(device_, semaphore, nullptr);
    finished_.clear();
    swapchain_ = VK_NULL_HANDLE;
}

void FrameSynchronization::close() noexcept {
    detach();
    for (auto semaphore : available_) api_.destroySemaphore(device_, semaphore, nullptr);
    for (auto fence : fences_) api_.destroyFence(device_, fence, nullptr);
    available_.clear();
    fences_.clear();
    slot_ = 0;
    device_ = VK_NULL_HANDLE;
}

void FrameSynchronization::wait(const char* operation) const {
    waitSlot(slot_, operation);
}

void FrameSynchronization::waitSlot(std::size_t slot, const char* operation) const {
    vkCheck(api_.wait(device_, 1, &fences_.at(slot), VK_TRUE, UINT64_MAX), operation);
}

void FrameSynchronization::waitAll() const {
    if (!fences_.empty())
        vkCheck(api_.wait(device_, static_cast<std::uint32_t>(fences_.size()), fences_.data(),
                          VK_TRUE, UINT64_MAX), "vkWaitForFences(editor viewport resize)");
}

VkResult FrameSynchronization::acquire(std::uint32_t& image) const {
    if (fences_.empty()) throw std::logic_error("Frame synchronization is closed");
    if (available_.empty()) {
        image = static_cast<std::uint32_t>(slot_);
        return VK_SUCCESS;
    }
    if (!swapchain_) throw std::logic_error("Missing swapchain");
    return api_.acquire(device_, swapchain_, UINT64_MAX, available_[slot_], VK_NULL_HANDLE, &image);
}

void FrameSynchronization::prepareSubmit(VkSubmitInfo& submitInfo, std::uint32_t image) const {
    static constexpr VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (!available_.empty()) {
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = &available_[slot_];
        submitInfo.pWaitDstStageMask = &waitStage;
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &finished_.at(image);
    } else if (image != slot_) {
        throw std::logic_error("Offscreen output does not match the frame slot");
    }
    // No fence reset on an out-of-date acquire or a failed recording.
    vkCheck(api_.reset(device_, 1, &fences_.at(slot_)), "vkResetFences");
}

VkResult FrameSynchronization::present(VkQueue queue, std::uint32_t image,const void* next) const {
    VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    presentInfo.pNext = next;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &finished_.at(image);
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &image;
    return api_.present(queue, &presentInfo);
}

void FrameSynchronization::advance() {
    if (fences_.empty()) throw std::logic_error("Frame synchronization is closed");
    slot_ = (slot_ + 1) % fences_.size();
}

void DeviceSwapchainHost::createOutput(HostFrontend& frontend, bool synchronized) {
    if (!info_.device || !output_.images.empty()) throw std::logic_error("Invalid output lifecycle");
    try {
        if (usesWindowSurface()) createSwapchain(frontend, synchronized);
        else createOffscreenOutput(frontend);
        createImageViews();
        if (swapchain_) sync_.attach(swapchain_, output_.images.size());
    } catch (...) {
        releaseOutput();
        throw;
    }
}

void DeviceSwapchainHost::releaseOutput() noexcept {
    timing_.detach();
    sync_.detach();
    for (auto view : output_.views) vkDestroyImageView(info_.device, view, nullptr);
    // Scene unload still reads the last extent and format after releasing the views.
    output_.views.clear();
    output_.images.clear();
    for (auto& image : offscreenOutputImages_) gpuAllocator_.destroyImage(image);
    offscreenOutputImages_.clear();
    if (swapchain_) vkDestroySwapchainKHR(info_.device, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
}

VkImageLayout DeviceSwapchainHost::presentationOutputLayout() const {
    return usesWindowSurface() ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

void DeviceSwapchainHost::createOffscreenOutput(HostFrontend& frontend) {
    const auto [width, height] = frontend.framebufferSize();
    if (width <= 0 || height <= 0) throw std::runtime_error("Invalid offscreen extent");
    output_.extent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
    output_.format = VK_FORMAT_B8G8R8A8_SRGB;
    offscreenOutputImages_.resize(slots_);
    output_.images.resize(slots_);
    for (std::size_t frame = 0; frame < slots_; ++frame) {
        auto& image = offscreenOutputImages_[frame];
        image = gpuAllocator_.createImage2D(output_.extent.width, output_.extent.height,
            output_.format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        output_.images[frame] = image.image;
    }
}

void DeviceSwapchainHost::createSwapchain(HostFrontend& frontend, bool synchronized) {
    const SwapchainSupport support = querySwapchainSupport(info_.physicalDevice);
    if (support.formats.empty() || support.presentModes.empty())
        throw std::runtime_error("No usable presentation surface");
    const VkSurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(support.formats);
    const VkPresentModeKHR presentMode = choosePresentMode(support.presentModes, synchronized);
    frontend.updatePresentationSync(synchronized);
    output_.presentMode = presentMode;
    const VkExtent2D extent = chooseExtent(support.capabilities, frontend);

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

    const std::array queueFamilies = {info_.graphicsQueueFamily, info_.presentQueueFamily};
    if (queueFamilies[0] != queueFamilies[1]) {
        createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        createInfo.queueFamilyIndexCount = static_cast<std::uint32_t>(queueFamilies.size());
        createInfo.pQueueFamilyIndices = queueFamilies.data();
    } else {
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    createInfo.preTransform = support.capabilities.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = presentMode;
    createInfo.flags |= timing_.flags();
    createInfo.clipped = VK_TRUE;

    VkSwapchainKHR created = VK_NULL_HANDLE;
    vkCheck(vkCreateSwapchainKHR(info_.device, &createInfo, nullptr, &created), "vkCreateSwapchainKHR");
    swapchain_ = created;
    timing_.attach(info_.device,swapchain_);
    vkCheck(
        vkGetSwapchainImagesKHR(info_.device, swapchain_, &imageCount, nullptr),
        "vkGetSwapchainImagesKHR");
    output_.images.resize(imageCount);
    vkCheck(
        vkGetSwapchainImagesKHR(info_.device, swapchain_, &imageCount, output_.images.data()),
        "vkGetSwapchainImagesKHR");

    output_.format = surfaceFormat.format;
    output_.extent = extent;
}

void DeviceSwapchainHost::createImageViews() {
    output_.views.reserve(output_.images.size());
    for (std::size_t index = 0; index < output_.images.size(); ++index) {
        VkImageViewCreateInfo createInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        createInfo.image = output_.images[index];
        createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        createInfo.format = output_.format;
        createInfo.components = {
            VK_COMPONENT_SWIZZLE_IDENTITY,
            VK_COMPONENT_SWIZZLE_IDENTITY,
            VK_COMPONENT_SWIZZLE_IDENTITY,
            VK_COMPONENT_SWIZZLE_IDENTITY,
        };
        createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        createInfo.subresourceRange.levelCount = 1;
        createInfo.subresourceRange.layerCount = 1;

        VkImageView view = VK_NULL_HANDLE;
        vkCheck(
            vkCreateImageView(info_.device, &createInfo, nullptr, &view),
            "vkCreateImageView");
        output_.views.push_back(view);
    }
}

VkSurfaceFormatKHR DeviceSwapchainHost::chooseSurfaceFormat(
    const std::vector<VkSurfaceFormatKHR>& formats) {
    const auto preferred = std::find_if(
        formats.begin(),
        formats.end(),
        [](const VkSurfaceFormatKHR& format) {
            return format.format == VK_FORMAT_B8G8R8A8_SRGB
                && format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        });
    return preferred != formats.end() ? *preferred : formats.front();
}

VkPresentModeKHR DeviceSwapchainHost::choosePresentMode(
    const std::vector<VkPresentModeKHR>& presentModes, bool synchronized) {
    return azurerender::rhi::selectPresentMode(presentModes, synchronized);
}

VkExtent2D DeviceSwapchainHost::chooseExtent(
    const VkSurfaceCapabilitiesKHR& capabilities, HostFrontend& frontend) const {
    if (capabilities.currentExtent.width != std::numeric_limits<std::uint32_t>::max()) {
        return capabilities.currentExtent;
    }

    const auto [width, height] = frontend.framebufferSize();
    VkExtent2D extent{
        static_cast<std::uint32_t>(width),
        static_cast<std::uint32_t>(height),
    };
    extent.width = std::clamp(
        extent.width,
        capabilities.minImageExtent.width,
        capabilities.maxImageExtent.width);
    extent.height = std::clamp(
        extent.height,
        capabilities.minImageExtent.height,
        capabilities.maxImageExtent.height);
    return extent;
}

} // namespace azurerender
