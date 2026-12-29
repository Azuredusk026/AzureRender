#pragma once
#include "render/ScenePlaybackSnapshot.hpp"
#include <vector>

struct AssetAnimation;
namespace azurerender {
struct RendererSceneState;
struct SceneFrameData;

// Runtime owns the playback clock. Multiple views consume one snapshot.
class ScenePlaybackBridge final {
public:
    enum class Command { TogglePause, Restart, Previous, Next, Describe };

    void resetForLoad() noexcept { state_ = {}; }
    void resetForReuse() noexcept {
        state_.clip = 0;
        state_.seconds = 0;
    }
    void restart() noexcept { setPlaying(true); }
    void setPlaying(bool playing) noexcept {
        state_.playing = playing;
        if (playing) state_.seconds = 0;
    }

    const ScenePlaybackSnapshot& current() const noexcept { return state_; }
    [[nodiscard]] ScenePlaybackSnapshot prepare(const SceneFrameData&, const RendererSceneState*) const;
    void publish(const ScenePlaybackSnapshot& presented) noexcept { state_ = presented; }
    void apply(Command, const std::vector<AssetAnimation>& clips);

private:
    ScenePlaybackSnapshot state_;
};
} // namespace azurerender
