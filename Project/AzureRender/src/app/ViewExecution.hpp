#pragma once

#include "render/RecordingPolicy.hpp"
#include "render/RecordingMetrics.hpp"
#include "render/RenderFrameContext.hpp"
#include "rhi/VulkanRhi.hpp"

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
    std::size_t frameIndex = 0;
    std::size_t scenePassCount = 0;
    ViewRecordingTimestamps timestamps;
    TransientResourcePool* transientResources = nullptr;
    std::uint64_t submission = 0;
    std::uint32_t graphicsFamily = VK_QUEUE_FAMILY_IGNORED;
    std::uint32_t computeFamily = VK_QUEUE_FAMILY_IGNORED;
    rhi::GraphQueueSubmission* queues = nullptr;
    std::function<void(VkCommandBuffer)> setCommandBuffer;
};

// Recorder addresses must be stable from declaration through the last worker.
// The device owns the actual command buffers and their submission fences.
class ViewRecording final {
public:
    using Clock = std::chrono::steady_clock;
    ViewRecording(RenderFrameBindings& bindings, VkCommandBuffer primary, bool serial,
                  rhi::DynamicRenderingCommands dispatch, bool countSubmissions);
    ViewRecording(const ViewRecording&) = delete;
    ViewRecording& operator=(const ViewRecording&) = delete;
    ~ViewRecording();

    VkCommandBuffer primary() const noexcept { return primary_; }
    Clock::time_point start() const noexcept { return start_; }
    const SceneSubmissionCounters& counters() const noexcept { return counters_; }
    ViewRecordingMetrics record(RenderGraph&, rhi::WorkerCommandPools&, RecordingWorkerPool&,
                                const ViewRecordingRequest&);

private:
    const Clock::time_point start_ = Clock::now();
    RenderFrameBindings& bindings_;
    VkCommandBuffer primary_;
    bool serial_;
    bool consumed_ = false;
    SceneSubmissionCounters counters_;
    rhi::VulkanCommandRecorder primaryRecorder_, serialRecorder_;
};

} // namespace azurerender
