#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace azurerender {
class RecordingWorkerPool;
class RenderGraph;
struct ViewRecordingMetrics;
struct ViewRecordingRequest;
namespace rhi {
class IGpuAllocator;
class VulkanCommandRecorder;
}

struct FrameExecutionDevice {
    VkDevice device;
    VkQueue graphics;
    VkQueue compute;
    std::uint32_t graphicsFamily;
    std::uint32_t computeFamily;
    rhi::IGpuAllocator& allocator;
};

// Device and allocator are borrowed through close(). The caller owns the
// presentation fence and semaphores. No window or scene is retained here.
class FrameExecutionHost final {
public:
    FrameExecutionHost();
    ~FrameExecutionHost();
    FrameExecutionHost(const FrameExecutionHost&) = delete;
    FrameExecutionHost& operator=(const FrameExecutionHost&) = delete;

    void open(FrameExecutionDevice device, std::size_t slots, bool disableParallelRecording);
    void close() noexcept;
    VkCommandPool commandPool() const noexcept;
    RecordingWorkerPool* preparationWorkers() const noexcept;
    bool serialRecording() const noexcept;
    bool usesSplitQueue() const noexcept;

    std::uint64_t submitted() const noexcept;
    std::uint64_t completed() const noexcept;
    std::uint64_t nextSubmission() const noexcept { return submitted() + 1; }

    void retire(std::size_t slot);
    void retireAll(bool trim = false);
    void resetWorkers(std::size_t slot, VkFence signalledFence);
    VkCommandBuffer begin(std::size_t slot);
    ViewRecordingMetrics record(RenderGraph& graph,
        rhi::VulkanCommandRecorder& recorder, rhi::VulkanCommandRecorder& serialRecorder,
        ViewRecordingRequest request);
    void submit(VkSubmitInfo submission, VkFence fence);
    void abandon() noexcept;

private:
    struct State;
    State& requireOpen();
    std::unique_ptr<State> state_;
};

} // namespace azurerender
