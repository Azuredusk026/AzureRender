#pragma once
#include <cstddef>

namespace azurerender {

// Immutable per-frame value. A different mesh may have fewer clips.
struct ScenePlaybackSnapshot {
    std::size_t clip = 0;
    float seconds = 0;
    bool playing = true;

    std::size_t clipForMesh(std::size_t key, std::size_t available) const noexcept {
        return !key && clip < available ? clip : 0;
    }
};

} // namespace azurerender
