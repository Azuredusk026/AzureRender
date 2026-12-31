#pragma once

#include "render/RenderSettings.hpp"

#include <cstddef>
#include <filesystem>
#include <string_view>
#include <vulkan/vulkan.h>

namespace azurerender {
class DeviceSwapchainHost;
struct FramePacingHistory;
struct FrameStatistics;
class GpuTimingHistory;
class ISceneRenderer;
class ResourceFrameTrace;

namespace capture {
struct PacingSamples {
    unsigned maximum;
    bool synchronized;
    const FramePacingHistory& history;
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
