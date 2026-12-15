#include "render/scene_passes/ScenePlaybackBridge.hpp"
#include "assets/GltfLoader.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <GLFW/glfw3.h>
#include <string>

namespace azurerender {
void ScenePlaybackBridge::onKey(int key, int action, const std::vector<AssetAnimation>& clips) {
    if (action != GLFW_PRESS) return;
    switch (key) {
    case GLFW_KEY_F4:
        return apply(Command::TogglePause, clips);
    case GLFW_KEY_F11:
        return apply(Command::Restart, clips);
    case GLFW_KEY_7:
        return apply(Command::Previous, clips);
    case GLFW_KEY_8:
        return apply(Command::Next, clips);
    case GLFW_KEY_9:
        return apply(Command::Describe, clips);
    default:
        return;
    }
}
void ScenePlaybackBridge::apply(Command command, const std::vector<AssetAnimation>& clips) {
    switch (command) {
    case Command::TogglePause:
        playing_ = !playing_;
        return;
    case Command::Restart:
        restart();
        return;
    case Command::Previous:
    case Command::Next:
        if (clips.empty()) return;
        clip_ = command == Command::Previous ? (clip_ + clips.size() - 1) % clips.size()
                                             : (clip_ + 1) % clips.size();
        time_ = 0;
        return;
    case Command::Describe:
        RuntimeDiagnostics::instance().print(
            "input", "Animation: " + (clips.empty() ? "none" : clips.at(clip_).name) + " index " +
                         std::to_string(clip_) + " time " + std::to_string(time_) + "s " +
                         (playing_ ? "playing" : "paused"));
        return;
    }
}
} // namespace azurerender
