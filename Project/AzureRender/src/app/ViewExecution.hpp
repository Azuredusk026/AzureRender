#pragma once

#include <vulkan/vulkan.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace azurerender {

class TransientResourcePool;
class RecordingWorkerPool;
class RenderGraph;

namespace rhi {
class VulkanCommandRecorder;
class WorkerCommandPools;
}

struct ViewRecordingTimestamps {
    VkQueryPool pool = VK_NULL_HANDLE;
    std::uint32_t frameQueryCount = 0;
    std::uint32_t maximumTimedPasses = 0;
    std::vector<std::string>* passNames = nullptr;
};

struct ViewRecordingRequest {
    VkCommandBuffer commandBuffer;
    std::size_t frameIndex;
    std::size_t scenePassCount;
    bool parallelRecordingDisabled;
    std::chrono::steady_clock::time_point recordingStart;
    ViewRecordingTimestamps timestamps;
    TransientResourcePool* transientResources = nullptr;
    std::uint64_t submission = 0;
};

struct ViewRecordingMetrics {
    double preparationMilliseconds = 0;
    double workerMilliseconds = 0;
    double executionMilliseconds = 0;
    double recordingMilliseconds = 0;
    std::size_t workerPasses = 0;
    std::size_t workerChunks = 0;
};

// The caller owns device setup, command-pool retirement, and queue submission.
ViewRecordingMetrics recordView(
    RenderGraph& graph,
    rhi::VulkanCommandRecorder& commandRecorder,
    rhi::VulkanCommandRecorder& serialSceneRecorder,
    rhi::WorkerCommandPools& workerCommandPools,
    RecordingWorkerPool& recordingWorkers,
    const ViewRecordingRequest& request);

} // namespace azurerender
