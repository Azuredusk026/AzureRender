#pragma once

#include "render/RecordingWorkerPool.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>
#include <optional>
#include <type_traits>
#include <utility>

namespace azurerender {

// Keep two bounded batches. Only the caller can publish resources. Reads may
// run concurrently and must not mutate the scene, the cache or another slot.
template<class Read, class Prepare>
void prepareSceneMeshes(std::size_t count, RecordingWorkerPool* workers, Read read, Prepare prepare) {
    if (!workers || count < 2) {
        for (std::size_t i = 0; i < count; ++i) prepare(i, read(i));
        return;
    }
    using Asset = std::decay_t<std::invoke_result_t<Read&, std::size_t>>;
    const auto width = std::min<std::size_t>(3, workers->recordingThreadCount() - 1);
    std::vector<std::optional<Asset>> current(1), next;
    current.front().emplace(read(0));
    for (std::size_t first = 0; first < count;) {
        const auto end = first + current.size();
        next.resize(std::min(width, count - end));
        std::vector<RecordingWorkerPool::Task> tasks;
        tasks.reserve(1 + next.size());
        tasks.emplace_back([&](std::size_t) {
            for (std::size_t i = first; i < end; ++i) {
                auto& slot = current[i - first];
                if (!slot) slot.emplace(read(i));
                prepare(i, std::move(*slot));
                slot.reset();
            }
        });
        for (std::size_t j = 0; j < next.size(); ++j) {
            tasks.emplace_back([&, j](std::size_t) {
                try {
                    next[j].emplace(read(end + j));
                } catch (...) {
                    // Retry on the owner in source order, with normal load diagnostics.
                }
            });
        }
        workers->runWithCaller(std::move(tasks));
        current.swap(next);
        first = end;
    }
}

} // namespace azurerender
