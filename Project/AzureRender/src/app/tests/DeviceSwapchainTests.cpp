#include "app/DeviceSwapchainHost.hpp"
#include "platform/GlfwFrontend.hpp"
#include "platform/HeadlessFrontend.hpp"
#include "platform/SurfaceLifecycle.hpp"
#include "rhi/VulkanResult.hpp"
#include "rhi/VulkanRhi.hpp"

#include <GLFW/glfw3.h>
#include <iostream>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <type_traits>

namespace {
using namespace azurerender;
using rhi::vkCheck;

void require(bool valid, const char* why) {
    if (!valid) throw std::runtime_error(why);
}

template<class Handle>
Handle handle(std::uintptr_t value) {
    if constexpr (std::is_pointer_v<Handle>) return reinterpret_cast<Handle>(value);
    else return static_cast<Handle>(value);
}

struct Trace {
    int created = 0, failAt = 0, resets = 0, waits = 0, acquisitions = 0, presentations = 0;
    bool invalid = false;
    std::set<VkFence> fences;
    std::set<VkSemaphore> semaphores;
    VkResult result = VK_SUCCESS;
    const void* chain=nullptr;
    VkSemaphore acquired{}, presented{};
    VkFence reset{}, waited{};
} trace;

VKAPI_ATTR VkResult VKAPI_CALL makeFence(VkDevice, const VkFenceCreateInfo* info,
                                       const VkAllocationCallbacks*, VkFence* fence) {
    trace.invalid |= (info->flags & VK_FENCE_CREATE_SIGNALED_BIT) == 0;
    *fence = handle<VkFence>(++trace.created);
    if (trace.created == trace.failAt) return VK_ERROR_OUT_OF_HOST_MEMORY;
    trace.fences.insert(*fence);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL freeFence(VkDevice, VkFence fence, const VkAllocationCallbacks*) {
    trace.invalid |= trace.fences.erase(fence) != 1;
}
VKAPI_ATTR VkResult VKAPI_CALL makeSemaphore(VkDevice, const VkSemaphoreCreateInfo*,
                                           const VkAllocationCallbacks*, VkSemaphore* semaphore) {
    *semaphore = handle<VkSemaphore>(++trace.created);
    if (trace.created == trace.failAt) return VK_ERROR_OUT_OF_HOST_MEMORY;
    trace.semaphores.insert(*semaphore);
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL freeSemaphore(VkDevice, VkSemaphore semaphore, const VkAllocationCallbacks*) {
    trace.invalid |= trace.semaphores.erase(semaphore) != 1;
}
VKAPI_ATTR VkResult VKAPI_CALL wait(VkDevice, std::uint32_t count, const VkFence* fences,
                                   VkBool32 all, std::uint64_t timeout) {
    trace.invalid |= all != VK_TRUE || timeout != UINT64_MAX;
    for (std::uint32_t i = 0; i < count; ++i) trace.invalid |= !trace.fences.count(fences[i]);
    ++trace.waits;
    trace.waited = count == 1 ? fences[0] : VK_NULL_HANDLE;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL reset(VkDevice, std::uint32_t count, const VkFence* fences) {
    trace.invalid |= count != 1 || !trace.fences.count(*fences);
    trace.reset = *fences;
    ++trace.resets;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL acquire(VkDevice, VkSwapchainKHR, std::uint64_t, VkSemaphore semaphore,
                                      VkFence fence, std::uint32_t* index) {
    trace.invalid |= fence != VK_NULL_HANDLE || !trace.semaphores.count(semaphore);
    trace.acquired = semaphore;
    ++trace.acquisitions;
    *index = 2;
    return trace.result;
}
VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue, const VkPresentInfoKHR* info) {
    trace.invalid |= info->swapchainCount != 1 || *info->pImageIndices != 2 || info->waitSemaphoreCount != 1;
    trace.chain=info->pNext;
    trace.presented = *info->pWaitSemaphores;
    ++trace.presentations;
    return trace.result;
}

void verifySync() {
    const FrameSyncDispatch dispatch{makeFence, freeFence, makeSemaphore, freeSemaphore, wait, reset, acquire, present};
    const auto device = handle<VkDevice>(10);
    const auto swapchain = handle<VkSwapchainKHR>(11);
    FrameSynchronization sync(dispatch);
    for (int failed = 1; failed <= 7; ++failed) {
        trace = {};
        trace.failAt = failed;
        bool rejected = false;
        try {
            sync.initialize(device, 2, true);
            sync.attach(swapchain, 3);
        } catch (const std::runtime_error&) { rejected = true; }
        require(rejected && trace.created == failed, "injected failure not observed");
        require(trace.semaphores.size() == (failed <= 4 ? 0u : 2u), "partial semaphore rollback");
        sync.close();
        sync.close();
        require(trace.fences.empty() && trace.semaphores.empty() && !trace.invalid, "invalid partial release");
    }
    trace = {};
    sync.initialize(device, 2, true);
    sync.attach(swapchain, 3);
    require(trace.fences.size() == 2 && trace.semaphores.size() == 5, "slot and image counts");
    const auto slots = trace.fences;
    sync.wait();
    std::uint32_t image = 0;
    trace.result = VK_ERROR_OUT_OF_DATE_KHR;
    require(sync.acquire(image) == VK_ERROR_OUT_OF_DATE_KHR && !trace.resets && !sync.slot(), "expired output");
    sync.detach();
    require(trace.fences == slots && trace.semaphores.size() == 2, "lost slots on resize");
    sync.attach(swapchain, 4);
    require(trace.semaphores.size() == 6, "resize signal count");
    VkSemaphore lastAcquire{}, lastFinished{};
    for (int frame = 0; frame < 2; ++frame) {
        trace.result = frame ? VK_SUCCESS : VK_SUBOPTIMAL_KHR;
        require(sync.acquire(image) == trace.result && image == 2, "acquire result");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sync.prepareSubmit(submit, image);
        require(submit.waitSemaphoreCount == 1 && submit.signalSemaphoreCount == 1
                && *submit.pWaitSemaphores == trace.acquired && trace.reset == sync.fence()
                && *submit.pWaitDstStageMask == VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, "slot submission");
        const void* chain=frame ? &submit : nullptr;
        require(sync.present(handle<VkQueue>(4), image,chain) == trace.result && trace.chain==chain
                && trace.presented == *submit.pSignalSemaphores, "present signal");
        if (frame) require(lastAcquire != trace.acquired && lastFinished == trace.presented, "mixed slot and image");
        lastAcquire = trace.acquired;
        lastFinished = trace.presented;
        sync.advance();
    }
    require(sync.slot() == 0 && trace.reset != sync.fence(), "second fence");
    sync.waitSlot(1, "targeted readback");
    require(trace.waited == trace.reset && sync.slot() == 0, "readback of previous slot");
    bool rejected = false;
    try { sync.waitSlot(2, "invalid slot"); } catch (const std::out_of_range&) { rejected = true; }
    require(rejected, "slot validation");
    sync.waitAll();
    sync.close();
    require(!trace.invalid && trace.waits == 3 && trace.resets == 2 && trace.acquisitions == 3
            && trace.presentations == 2 && trace.fences.empty() && trace.semaphores.empty(), "window call counts");
    trace = {};
    sync.initialize(device, 2, false);
    for (unsigned frame = 0; frame < 4; ++frame) {
        sync.wait();
        require(sync.acquire(image) == VK_SUCCESS && image == frame % 2, "offscreen slot");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        sync.prepareSubmit(submit, image);
        require(!submit.waitSemaphoreCount && !submit.signalSemaphoreCount, "offscreen semaphore");
        sync.advance();
    }
    sync.close();
    require(!trace.invalid && trace.waits == 4 && trace.resets == 4 && trace.created == 2
            && !trace.acquisitions && !trace.presentations && trace.fences.empty(), "offscreen call counts");
    std::cout << "7 injected creation failures, 3 acquires, 2 presents, 4 offscreen slots\n";
}

void verifySuspension() {
    struct Window {
        bool closed = false;
        int waits = 0;
        bool shouldClose() const { return closed; }
        std::pair<int, int> framebufferSize() const { return {waits < 2 ? 0 : 50, 80}; }
        void waitEventsTimeout(double) { ++waits; }
    } window;
    require(waitForDrawableSurface(window) && window.waits == 2, "zero size recovery");
    window = {};
    require(!waitForDrawableSurface(window, [&] { window.closed = true; return true; })
            && !window.waits, "closed while suspended");
}
void renderOne(DeviceSwapchainHost& host) {
    const auto& device = host.info();
    auto& sync = host.sync();
    sync.wait();
    std::uint32_t image = 0;
    const auto acquired = sync.acquire(image);
    if (acquired != VK_SUBOPTIMAL_KHR) vkCheck(acquired, "acquire");
    VkCommandPoolCreateInfo create{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    create.queueFamilyIndex = device.graphicsQueueFamily;
    VkCommandPool pool{};
    vkCheck(vkCreateCommandPool(device.device, &create, nullptr, &pool), "create pool");
    try {
        {
            rhi::VulkanRhi backend(device.device, device.physicalDevice, device.graphicsQueue, pool, host.allocator());
            const auto bindings = host.renderDevice(backend, nullptr);
            require(bindings.device == device.device && bindings.physicalDevice == device.physicalDevice &&
                    bindings.allocator == &host.allocator() && bindings.rhi == &backend &&
                    bindings.graphicsQueueFamily == device.graphicsQueueFamily && bindings.maxFramesInFlight == 2,
                    "Device generation and frame slots");
            require(bindings.maxDrawIndirectCount == device.properties.limits.maxDrawIndirectCount &&
                    bindings.descriptorLimits.maxImageDimension2D == device.properties.limits.maxImageDimension2D &&
                    bindings.computeShaders == device.computeShaderSupported &&
                    bindings.bindlessTextures == device.bindlessTexturesSupported &&
                    bindings.multiDrawIndirect == device.multiDrawIndirectSupported &&
                    bindings.localReadEnabled == device.localReadEnabled, "Device limits and capabilities");
        }
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocation.commandPool = pool;
        allocation.commandBufferCount = 1;
        allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        VkCommandBuffer cmd{};
        vkCheck(vkAllocateCommandBuffers(device.device, &allocation, &cmd), "allocate");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        vkCheck(vkBeginCommandBuffer(cmd, &begin), "begin");
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        barrier.newLayout = host.presentationOutputLayout();
        barrier.image = host.output().images.at(image);
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        vkCheck(vkEndCommandBuffer(cmd), "end");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        sync.prepareSubmit(submit, image);
        vkCheck(vkQueueSubmit(device.graphicsQueue, 1, &submit, sync.fence()), "submit");
        if (host.usesWindowSurface()) {
            const auto result = sync.present(device.presentQueue, image);
            if (result != VK_SUBOPTIMAL_KHR) vkCheck(result, "present");
        }
        const auto submittedSlot = sync.slot();
        sync.advance();
        sync.waitSlot(submittedSlot, "read back previous output");
        require(sync.slot() != submittedSlot, "readback did not change current slot");
    } catch (...) {
        vkDeviceWaitIdle(device.device);
        vkDestroyCommandPool(device.device, pool, nullptr);
        throw;
    }
    vkDestroyCommandPool(device.device, pool, nullptr);
}

VKAPI_ATTR VkResult VKAPI_CALL failFence(VkDevice, const VkFenceCreateInfo*,
                                        const VkAllocationCallbacks*, VkFence*) {
    return VK_ERROR_OUT_OF_HOST_MEMORY;
}

void verifyDevice(bool windowed) {
    HostFrontendConfig config;
    config.visible = false;
    config.width = 320;
    config.height = 200;
    auto frontend = windowed ? makeGlfwHostFrontend(config) : makeHeadlessHostFrontend(config);
    if (!windowed) {
        FrameSyncDispatch failure;
        failure.createFence = failFence;
        DeviceSwapchainHost interrupted(failure);
        bool failed = false;
        try { interrupted.open(*frontend, {}, 2); }
        catch (const std::runtime_error& error) {
            failed = std::string(error.what()).find("vkCreateFence") != std::string::npos;
        }
        require(failed && !interrupted.info().instance && !interrupted.info().device, "partial device cleanup");
    }
    DeviceSwapchainHost host;
    host.open(*frontend, {}, 2);
    require(host.usesWindowSurface() == windowed, "surface selection");
    const auto device = host.info().device;
    const auto slot = host.sync().fence();
    for (int generation = 0; generation < 2; ++generation) {
        if (generation) {
            config.width = 448;
            config.height = 288;
            if (windowed) {
                glfwSetWindowSize(frontend->nativeHandle(), 448, 288);
                frontend->pollEvents();
            }
        }
        auto resized = !windowed && generation ? makeHeadlessHostFrontend(config) : nullptr;
        auto& source = resized ? *resized : *frontend;
        require(waitForDrawableSurface(source), "drawable surface");
        host.createOutput(source, false);
        const auto& output = host.output();
        const auto size = source.framebufferSize();
        require(!output.images.empty() && output.images.size() == output.views.size(), "output views");
        require(output.extent.width == static_cast<std::uint32_t>(size.first)
                && output.extent.height == static_cast<std::uint32_t>(size.second), "output size");
        require(host.info().device == device && host.sync().fence() == slot, "device or slots replaced");
        require(host.allocator().statistics().liveImages == (windowed ? 0u : 2u), "image ownership");
        std::cout << (windowed ? "window" : "offscreen") << " generation=" << generation
                  << " extent=" << output.extent.width << 'x' << output.extent.height
                  << " images=" << output.images.size() << " graphics=" << host.info().graphicsQueueFamily
                  << " present=" << host.info().presentQueueFamily << '\n';
        renderOne(host);
        renderOne(host);
        vkCheck(vkDeviceWaitIdle(device), "wait for output");
        host.releaseOutput();
        require(host.output().images.empty() && host.output().views.empty()
                && !host.allocator().statistics().liveImages, "output release");
    }
    host.close();
    host.close();
    require(!host.info().device && !host.info().instance && !host.surface(), "device release");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            SwapchainTiming timing;
            timing.request(true);
            require(!timing.next(1) && !timing.flags() && timing.report()["stage"]=="none",
                    "No query without device negotiation");
            timing.finish();
            timing.detach();
            timing.request(false);
            require(timing.report().is_null() && !timing.next(2),"Disabled by default");
            verifySync();
            verifySuspension();
        } else if (argc == 2 && std::string(argv[1]) == "--gpu") {
            verifyDevice(false);
            verifyDevice(true);
        } else return 2;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
