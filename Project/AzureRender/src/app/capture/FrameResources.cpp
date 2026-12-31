#include "app/capture/FrameResources.hpp"

#include "app/FrameStatistics.hpp"
#include "render/GameUiRenderer.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "runtime/LevelSession.hpp"

#include <algorithm>

namespace azurerender::capture {
void FrameResources::observe(std::uint64_t frame, std::uint64_t revision, CpuFrameCost cost,
                             const std::vector<double>* physics, const rhi::IGpuAllocator& allocator,
                             const LevelSession* levels, const GameUiRenderer* ui) {
    if (frame % 240 && revision == revision_) return;

    ResourceFrameSample row;
    row.frame = frame;
    row.revision = revision;
    row.committed = revision != revision_;
    row.workMs = cost.workMs;
    row.waitMs = cost.waitMs;
    if (physics && !physics->empty())
        row.physicsMaxMs = *std::max_element(physics->begin(), physics->end());

    const auto& memory = allocator.statistics();
    row.buffers = memory.liveBuffers;
    row.images = memory.liveImages;
    row.bufferBytes = memory.liveBufferBytes;
    row.imageBytes = memory.liveImageBytes;
    if (levels) {
        row.commitMs = levels->lastCommitMilliseconds();
        row.loading = levels->loading();
        row.cachedCandidates = levels->cachedCandidates();
        row.requestGeneration = levels->requestGeneration();
        row.loadError = levels->lastError();
    }
    if (ui) {
        const auto geometry = ui->statistics();
        row.uiActiveGeometry = geometry.activeGeometry;
        row.uiRetiredGeometry = geometry.retiredGeometry;
        row.uiBuffers = geometry.buffers;
    }
    samples_.record(row);
    revision_ = revision;
}
} // namespace azurerender::capture
