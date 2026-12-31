#pragma once

#include "render/RenderSettings.hpp"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <string_view>
#include <vulkan/vulkan.h>

namespace azurerender {
class DeviceSwapchainHost;
struct FrameStatistics;
class GpuTimingHistory;
class ISceneRenderer;
class ResourceFrameTrace;

namespace capture {
struct PacingSamples {
    unsigned maximum, effective;
    bool synchronized;
    std::uint64_t rateChanges, waitFrames;
    double waitMs;
    const std::deque<std::uint64_t>& returnFrames;
    const std::deque<double>& intervals;
};

struct PerformanceReport {
    const GpuTimingHistory& timings;
    const FrameStatistics& cpu;
    const ResourceFrameTrace& resources;
    const DeviceSwapchainHost& device;
    const ISceneRenderer* scene;
    VkExtent2D extent;
    RenderSettings::RenderPath path;
    std::string_view asset;
    std::size_t traceFrames;
    PacingSamples pacing;

    // The device and frame histories are borrowed for the duration of write().
    void write(const std::filesystem::path& outputPath) const;
};
} // namespace capture
} // namespace azurerender
