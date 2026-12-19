#include "app/SwapchainTiming.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <nlohmann/json.hpp>
#include <thread>

namespace azurerender {
void SwapchainTiming::request(const bool enabled) {
    *this=SwapchainTiming{};
    requested_=enabled;
    if(enabled) status_="unavailable in Vulkan headers";
}

#if defined(VK_EXT_present_timing) && VK_EXT_PRESENT_TIMING_SPEC_VERSION >= 3
namespace {
bool hasExtension(const std::vector<VkExtensionProperties>& list,const char* name) {
    return std::any_of(list.begin(),list.end(),[&](const auto& e){return std::strcmp(e.extensionName,name)==0;});
}
} // namespace

void SwapchainTiming::instanceExtensions(std::vector<const char*>& extensions) {
    if(!requested_) return;
    status_="surface capabilities unavailable";
    std::uint32_t count=0;
    if(vkEnumerateInstanceExtensionProperties(nullptr,&count,nullptr)!=VK_SUCCESS || !count) return;
    std::vector<VkExtensionProperties> list(count);
    if(vkEnumerateInstanceExtensionProperties(nullptr,&count,list.data())!=VK_SUCCESS) return;
    constexpr auto name=VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
    if(!hasExtension(list,name)) return;
    if(std::none_of(extensions.begin(),extensions.end(),[&](const char* ext){return std::strcmp(ext,name)==0;}))
        extensions.push_back(name);
    instanceReady_=true;
}

void SwapchainTiming::negotiate(VkInstance instance,VkPhysicalDevice physical,VkSurfaceKHR surface,
                               const std::vector<VkExtensionProperties>& available,
                               std::vector<const char*>& extensions,VkDeviceCreateInfo& device,
                               PresentTimingFeatures& features) {
    if(!instanceReady_ || !surface) return;
    status_="device extension unavailable";
    constexpr const char* required[]={VK_EXT_PRESENT_TIMING_EXTENSION_NAME,VK_KHR_PRESENT_ID_2_EXTENSION_NAME,
                                      VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME};
    for(const auto name:required) if(!hasExtension(available,name)) return;
    VkPhysicalDeviceFeatures2 supported{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    supported.pNext=&features.id;
    features.id.pNext=&features.timing;
    vkGetPhysicalDeviceFeatures2(physical,&supported);
    status_="timing or present ID feature unavailable";
    if(!features.id.presentId2 || !features.timing.presentTiming) return;
    status_="surface timing unsupported";
    const auto get=reinterpret_cast<PFN_vkGetPhysicalDeviceSurfaceCapabilities2KHR>(
        vkGetInstanceProcAddr(instance,"vkGetPhysicalDeviceSurfaceCapabilities2KHR"));
    if(!get) return;
    VkSurfaceCapabilitiesPresentId2KHR id{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR};
    VkPresentTimingSurfaceCapabilitiesEXT caps{VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT};
    VkPhysicalDeviceSurfaceInfo2KHR info{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR};
    VkSurfaceCapabilities2KHR result{VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR};
    info.surface=surface;
    result.pNext=&id;
    id.pNext=&caps;
    if(get(physical,&info,&result)!=VK_SUCCESS || !id.presentId2Supported || !caps.presentTimingSupported) return;
    status_="no first-pixel timestamps";
    const auto visible=VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_VISIBLE_BIT_EXT;
    const auto output=VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT;
    stage_=caps.presentStageQueries&visible ? visible : (caps.presentStageQueries&output);
    if(!stage_) return;
    for(const auto name:required)
        if(std::none_of(extensions.begin(),extensions.end(),[&](const char* ext){return std::strcmp(name,ext)==0;}))
            extensions.push_back(name);
    features.timing.presentAtAbsoluteTime=VK_FALSE;
    features.timing.presentAtRelativeTime=VK_FALSE;
    features.timing.pNext=const_cast<void*>(device.pNext);
    device.pNext=&features.id;
    enabled_=true;
    status_="awaiting swapchain";
}

VkSwapchainCreateFlagsKHR SwapchainTiming::flags() const {
    return enabled_ ? VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT|VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR : 0;
}

void SwapchainTiming::attach(VkDevice device,VkSwapchainKHR swapchain) {
    if(!enabled_) return;
    ++generation_;
    device_=device;
    swapchain_=swapchain;
    query_=reinterpret_cast<PFN_vkGetPastPresentationTimingEXT>(
        vkGetDeviceProcAddr(device,"vkGetPastPresentationTimingEXT"));
    const auto domains=reinterpret_cast<PFN_vkGetSwapchainTimeDomainPropertiesEXT>(
        vkGetDeviceProcAddr(device,"vkGetSwapchainTimeDomainPropertiesEXT"));
    const auto resize=reinterpret_cast<PFN_vkSetSwapchainPresentTimingQueueSizeEXT>(
        vkGetDeviceProcAddr(device,"vkSetSwapchainPresentTimingQueueSizeEXT"));
    status_="missing timing entry points";
    if(!query_ || !domains || !resize) return;
    VkSwapchainTimeDomainPropertiesEXT properties{VK_STRUCTURE_TYPE_SWAPCHAIN_TIME_DOMAIN_PROPERTIES_EXT};
    std::uint64_t counter{};
    status_="no local time domain";
    if(domains(device,swapchain,&properties,&counter)!=VK_SUCCESS || properties.timeDomainCount==0) return;
    std::vector<VkTimeDomainKHR> kinds(properties.timeDomainCount);
    std::vector<std::uint64_t> ids(properties.timeDomainCount);
    properties.pTimeDomains=kinds.data();
    properties.pTimeDomainIds=ids.data();
    if(domains(device,swapchain,&properties,&counter)!=VK_SUCCESS) return;
    const auto end=kinds.begin()+properties.timeDomainCount;
    const auto it=std::find(kinds.begin(),end,VK_TIME_DOMAIN_PRESENT_STAGE_LOCAL_EXT);
    if(it==end) return;
    domainId_=ids[it-kinds.begin()];
    status_="timing queue unavailable";
    if(resize(device,swapchain,capacity)!=VK_SUCCESS) return;
    status_="enabled";
    active_=true;
}

const void* SwapchainTiming::next(std::uint64_t frame) {
    if(!active_) return nullptr;
    collect();
    if(!active_ || pending_>=capacity || frame<=frame_) {
        ++skipped_;
        return nullptr;
    }
    // No target time or pacing flag: observe the existing FIFO/mailbox behaviour.
    frame_=frame;
    id_.swapchainCount=1;
    id_.pPresentIds=&frame_;
    id_.pNext=&list_;
    list_.swapchainCount=1;
    list_.pTimingInfos=&timing_;
    timing_.timeDomainId=domainId_;
    timing_.presentStageQueries=stage_;
    ++pending_;
    ++sent_;
    return &id_;
}

void SwapchainTiming::collect() {
    if(!active_ || !pending_) return;
    VkPastPresentationTimingInfoEXT info{VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_INFO_EXT};
    info.swapchain=swapchain_;
    std::array<VkPastPresentationTimingEXT,16> entries{};
    std::array<std::array<VkPresentStageTimeEXT,4>,16> stages{};
    for(std::size_t i=0;i<entries.size();++i) {
        entries[i].sType=VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_EXT;
        entries[i].presentStageCount=static_cast<std::uint32_t>(stages[i].size());
        entries[i].pPresentStages=stages[i].data();
    }
    VkPastPresentationTimingPropertiesEXT properties{VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_PROPERTIES_EXT};
    properties.presentationTimingCount=static_cast<std::uint32_t>(entries.size());
    properties.pPresentationTimings=entries.data();
    const auto result=query_(device_,&info,&properties);
    if(result!=VK_SUCCESS && result!=VK_INCOMPLETE) {
        status_="timing query failed";
        active_=false;
        return;
    }
    for(std::size_t i=0;i<properties.presentationTimingCount;++i) {
        const auto& item=entries[i];
        if(!item.reportComplete) continue;
        if(pending_) --pending_;
        ++complete_;
        std::uint64_t time=0;
        for(std::size_t j=0;j<std::min<std::size_t>(item.presentStageCount,stages[i].size());++j)
            if(stages[i][j].stage==stage_) time=stages[i][j].time;
        if(samples_.size()==8192) samples_.pop_front();
        samples_.push_back({item.presentId,time,item.timeDomainId,properties.timeDomainsCounter,
                            generation_,static_cast<std::uint32_t>(item.timeDomain)});
    }
}
#else
void SwapchainTiming::instanceExtensions(std::vector<const char*>&) {}
void SwapchainTiming::negotiate(VkInstance,VkPhysicalDevice,VkSurfaceKHR,const std::vector<VkExtensionProperties>&,
                               std::vector<const char*>&,VkDeviceCreateInfo&,PresentTimingFeatures&) {}
VkSwapchainCreateFlagsKHR SwapchainTiming::flags() const {return 0;}
void SwapchainTiming::attach(VkDevice,VkSwapchainKHR) {}
const void* SwapchainTiming::next(std::uint64_t) {return nullptr;}
void SwapchainTiming::collect() {}
#endif

void SwapchainTiming::detach() noexcept {
    active_=false;
    pending_=0;
}

void SwapchainTiming::finish() {
    if(!active_) return;
    // A bounded drain after the render loop. No present waits on a query during playback.
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(200);
    while(active_ && pending_ && std::chrono::steady_clock::now()<deadline) {
        collect();
        if(pending_) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}

nlohmann::json SwapchainTiming::report() const {
    if(!requested_) return nullptr;
    const char* stage="none";
#if defined(VK_EXT_present_timing) && VK_EXT_PRESENT_TIMING_SPEC_VERSION >= 3
    if(stage_==VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT) stage="first-pixel-out";
    if(stage_==VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_VISIBLE_BIT_EXT) stage="first-pixel-visible";
#endif
    auto series=nlohmann::json::array();
    for(const auto& s:samples_) {
        series.push_back({{"frame",s.id},{"ns",s.time},{"domain",s.domain},{"domainId",s.domainId},
                          {"epoch",s.epoch},{"generation",s.generation}});
    }
    return {{"status",status_},{"stage",stage},{"requests",sent_},{"complete",complete_},
            {"skipped",skipped_},{"series",std::move(series)}};
}
} // namespace azurerender
