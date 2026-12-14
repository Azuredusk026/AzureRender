#pragma once

#include "render/RenderGraph.hpp"
#include "render/RecordingHistory.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>
#include <string_view>
#include <cstdint>
#include <functional>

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

inline RecordingMode recordingMode(bool disabled, const char* option) noexcept {
    if (disabled) return RecordingMode::Serial;
    const std::string_view value(option ? option : "");
    if (value == "auto") return RecordingMode::Automatic;
    if (value == "serial") return RecordingMode::Serial;
    return RecordingMode::Secondary;
}

inline std::size_t recordingSignature(const std::vector<RenderGraphPass>& passes,
                                      const std::vector<RenderGraph::PassId>& order,
                                      bool split) noexcept {
    std::size_t value = split;
    const auto add = [&](std::size_t part) {
        value ^= part + 0x9e3779b9u + (value << 6) + (value >> 2);
    };
    for (auto id : order) {
        const auto& p = passes[id];
        add(id); add(std::hash<std::string_view>{}(p.name));
        add(static_cast<std::size_t>(p.queue)); add(p.parallelRecording); add(p.graphicsPass);
        add(p.recordingChunks.size()); add(p.recordCommands.target_type().hash_code());
        add(std::hash<VkRenderPass>{}(p.renderPass.renderPass));
        add(p.renderPass.extent.width); add(p.renderPass.extent.height);
        add(p.reads.size()); add(p.writes.size()); add(p.uses.size()); add(p.dependencies.size());
        for (const auto& use : p.uses) {
            add(use.resource); add(static_cast<std::size_t>(use.usage)); add(use.write);
        }
        for (auto dependency : p.dependencies) add(dependency);
    }
    return value;
}

} // namespace azurerender
