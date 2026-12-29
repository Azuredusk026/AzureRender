#pragma once

#include "runtime/ScenePlaybackBridge.hpp"
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>

namespace azurerender {
inline void dispatchPlaybackKey(ScenePlaybackBridge& playback, int key, int action,
                                const std::vector<AssetAnimation>& clips) {
    if (action != GLFW_PRESS) return;
    using Command = ScenePlaybackBridge::Command;
    switch (key) {
    case GLFW_KEY_F4: return playback.apply(Command::TogglePause, clips);
    case GLFW_KEY_F11: return playback.apply(Command::Restart, clips);
    case GLFW_KEY_7: return playback.apply(Command::Previous, clips);
    case GLFW_KEY_8: return playback.apply(Command::Next, clips);
    case GLFW_KEY_9: return playback.apply(Command::Describe, clips);
    default: return;
    }
}
} // namespace azurerender
