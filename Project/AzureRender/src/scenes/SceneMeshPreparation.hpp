#pragma once

#include "render/RecordingWorkerPool.hpp"

#include <cstddef>
#include <optional>
#include <type_traits>
#include <utility>

namespace azurerender {

// Decode at most one additional mesh while the owner prepares the current one.
template<class Read, class Prepare>
void prepareSceneMeshes(std::size_t count, RecordingWorkerPool* workers, Read read, Prepare prepare) {
    using Asset = std::decay_t<std::invoke_result_t<Read&, std::size_t>>;
    std::optional<Asset> next;
    for (std::size_t index = 0; index < count; ++index) {
        auto asset = next ? std::move(*next) : read(index);
        next.reset();
        if (!workers || index + 1 == count) {
            prepare(index, std::move(asset));
            continue;
        }
        workers->runWithCaller({
            [&](std::size_t) { prepare(index, std::move(asset)); },
            [&](std::size_t) {
                try {
                    next.emplace(read(index + 1));
                } catch (...) {
                    // Retry on the owner in source order, with normal load diagnostics.
                }
            },
        });
    }
}

} // namespace azurerender
