#pragma once
#include <cstddef>
#include <vector>
struct AssetAnimation;
namespace azurerender {
class ScenePlaybackBridge final {
  public:
    enum class Command { TogglePause, Restart, Previous, Next, Describe };

    void resetForLoad() noexcept { *this = {}; }
    void resetForReuse() noexcept {
        clip_ = 0;
        time_ = 0;
    }
    void restart() noexcept { setPlaying(true); }
    void setPlaying(bool playing) noexcept {
        playing_ = playing;
        if (playing) time_ = 0;
    }
    void advance(float deltaSeconds) noexcept {
        if (playing_) time_ += deltaSeconds;
    }

    // Only successful presentations on the primary mesh select a global clip.
    void presented(std::size_t meshKey, std::size_t clip) noexcept {
        if (!meshKey) clip_ = clip;
    }
    std::size_t clipForMesh(std::size_t meshKey) const noexcept { return meshKey ? 0 : clip_; }
    std::size_t clip() const noexcept { return clip_; }
    float time() const noexcept { return time_; }
    bool playing() const noexcept { return playing_; }

    void apply(Command, const std::vector<AssetAnimation>& clips);
    void onKey(int key, int action, const std::vector<AssetAnimation>& clips);

  private:
    std::size_t clip_ = 0;
    float time_ = 0;
    bool playing_ = true;
};
} // namespace azurerender
