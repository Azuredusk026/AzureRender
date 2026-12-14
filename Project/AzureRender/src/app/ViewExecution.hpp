#pragma once

#include "render/RecordingPolicy.hpp"

#include <vulkan/vulkan.h>

#include <chrono>
#include <functional>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace azurerender {

class TransientResourcePool;
class RecordingWorkerPool;

namespace rhi {
class VulkanCommandRecorder;
class WorkerCommandPools;
class GraphQueueSubmission;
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
    std::uint32_t graphicsFamily = VK_QUEUE_FAMILY_IGNORED;
    std::uint32_t computeFamily = VK_QUEUE_FAMILY_IGNORED;
    rhi::GraphQueueSubmission* queues = nullptr;
    std::function<void(VkCommandBuffer)> setCommandBuffer;
};

struct ViewRecordingMetrics {
    double preparationMilliseconds = 0;
    double workerMilliseconds = 0;
    double executionMilliseconds = 0;
    double recordingMilliseconds = 0;
    std::size_t workerPasses = 0;
    std::size_t workerChunks = 0;
    RecordingWorkload eligible;
    double eligibleMicroseconds = 0;
    bool usedSecondary = false;
    bool usedExecutionBound = false;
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
