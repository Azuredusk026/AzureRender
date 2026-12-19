#pragma once

#include <vulkan/vulkan.h>
#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <deque>
#include <vector>

namespace azurerender {

// Opt-in observation of presentation engine events. Owns no Vulkan handles.
// Keep device feature structures alive only until vkCreateDevice returns.
struct PresentTimingFeatures {
#if defined(VK_EXT_present_timing) && VK_EXT_PRESENT_TIMING_SPEC_VERSION >= 3
    VkPhysicalDevicePresentId2FeaturesKHR id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR};
    VkPhysicalDevicePresentTimingFeaturesEXT timing{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT};
#endif
};

class SwapchainTiming {
public:
    void request(bool enabled);
    void instanceExtensions(std::vector<const char*>&);
    void negotiate(VkInstance,VkPhysicalDevice,VkSurfaceKHR,const std::vector<VkExtensionProperties>&,
                   std::vector<const char*>&, VkDeviceCreateInfo&, PresentTimingFeatures&);
    VkSwapchainCreateFlagsKHR flags() const;
    void attach(VkDevice,VkSwapchainKHR);
    const void* next(std::uint64_t frame);
    void finish();
    void detach() noexcept;
    nlohmann::json report() const;

private:
    struct Sample {
        std::uint64_t id, time, domainId, epoch, generation;
        std::uint32_t domain;
    };
    static constexpr unsigned capacity=128;
    bool requested_=false, instanceReady_=false, enabled_=false, active_=false;
    const char* status_="disabled";
    std::uint64_t generation_=0, domainId_=0, frame_=0, sent_=0, complete_=0, skipped_=0;
    unsigned pending_=0;
    std::deque<Sample> samples_;
    void collect();
#if defined(VK_EXT_present_timing) && VK_EXT_PRESENT_TIMING_SPEC_VERSION >= 3
    VkDevice device_{};
    VkSwapchainKHR swapchain_{};
    PFN_vkGetPastPresentationTimingEXT query_{};
    VkPresentStageFlagsEXT stage_{};
    VkPresentId2KHR id_{VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR};
    VkPresentTimingInfoEXT timing_{VK_STRUCTURE_TYPE_PRESENT_TIMING_INFO_EXT};
    VkPresentTimingsInfoEXT list_{VK_STRUCTURE_TYPE_PRESENT_TIMINGS_INFO_EXT};
#endif
};
} // namespace azurerender
