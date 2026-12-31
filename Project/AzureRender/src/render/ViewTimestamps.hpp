#pragma once

#include "render/RenderSettings.hpp"
#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {

class ISceneRenderer;

struct ViewRecordingTimestamps {
    VkQueryPool pool = VK_NULL_HANDLE;
    std::uint32_t frameQueryCount = 0;
    std::uint32_t maximumTimedPasses = 0;
    std::vector<std::string>* passNames = nullptr;
};

struct ViewQueryDispatch {
    PFN_vkCreateQueryPool create = vkCreateQueryPool;
    PFN_vkDestroyQueryPool destroy = vkDestroyQueryPool;
    PFN_vkGetQueryPoolResults read = vkGetQueryPoolResults;
};

struct SubmittedView {
    std::uint64_t frame = 0;
    RenderSettings::RenderPath path{};
    std::uint64_t localSerial = 0;
    bool inspected = false;
    // Identity only. Resolve against a live renderer before retiring local reads.
    const ISceneRenderer* localOwner = nullptr;
};

struct ViewTimings {
    SubmittedView submission{};
    bool complete = false;
    // An inspector can still display the outer interval without the inner marks.
    double frameMs = -1, shadowMs = -1, sceneMs = -1, postMs = -1;
    struct Pass {
        std::string name;
        double milliseconds;
    };
    std::vector<Pass> passes;
};

// Pools belong to the device generation. Only a retired frame slot can be
// read or reused. An abandoned recording never becomes a pending submission.
class ViewTimestamps final {
public:
    static constexpr std::uint32_t frameQueries = 4;
    static constexpr std::uint32_t maxPasses = 64;

    explicit ViewTimestamps(std::size_t slots, ViewQueryDispatch api = {});
    ViewTimestamps(const ViewTimestamps&) = delete;
    ViewTimestamps& operator=(const ViewTimestamps&) = delete;
    ~ViewTimestamps();

    void open(VkDevice device, std::uint32_t validBits, double periodNs, bool perPass);
    void close() noexcept;
    ViewRecordingTimestamps prepare(std::size_t slot, bool perPass);
    void submitted(std::size_t slot, SubmittedView tag) noexcept;
    std::optional<ViewTimings> retire(std::size_t slot);
    std::optional<std::size_t> oldest() const noexcept;

private:
    struct Slot {
        VkQueryPool pool = VK_NULL_HANDLE;
        std::vector<std::string> names;
        std::optional<SubmittedView> pending;
        bool queriesIssued = false;
    };
    ViewQueryDispatch api_;
    std::vector<Slot> slots_;
    VkDevice device_ = VK_NULL_HANDLE;
    bool perPass_ = false;
    std::uint64_t mask_ = 0;
    double tickMs_ = 0;
};
} // namespace azurerender
