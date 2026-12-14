#pragma once

#include "render/RenderGraph.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace azurerender {

struct RecordingWorkload {
    std::size_t passes = 0;
    std::size_t chunks = 0;
    std::size_t largestPassChunks = 0;
};

inline std::size_t recordingChunkCount(const RenderGraphPass& pass, bool splitQueues) noexcept {
    if (!pass.parallelRecording || (splitQueues && pass.queue != RenderGraphQueue::Graphics))
        return 0;
    return std::max<std::size_t>(1, pass.recordingChunks.size());
}

// Count the compiled graph independently of the caller's recording mode.
inline RecordingWorkload recordingWorkload(const std::vector<RenderGraphPass>& passes,
                                           const std::vector<RenderGraph::PassId>& order,
                                           bool splitQueues) noexcept {
    RecordingWorkload result;
    for (const auto pass : order) {
        const auto count = recordingChunkCount(passes[pass], splitQueues);
        if (!count) continue;
        ++result.passes;
        result.chunks += count;
        result.largestPassChunks = std::max(result.largestPassChunks, count);
    }
    return result;
}

} // namespace azurerender
