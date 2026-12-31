#pragma once

#include "runtime/ScenePlaybackBridge.hpp"
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>
#include <optional>

namespace azurerender {
[[nodiscard]] inline std::optional<ScenePlaybackBridge::Command> playbackCommand(int key, int action) noexcept {
    if (action != GLFW_PRESS) return std::nullopt;
    using Command = ScenePlaybackBridge::Command;
    switch (key) {
    case GLFW_KEY_F4: return Command::TogglePause;
    case GLFW_KEY_F11: return Command::Restart;
    case GLFW_KEY_7: return Command::Previous;
    case GLFW_KEY_8: return Command::Next;
    case GLFW_KEY_9: return Command::Describe;
    default: return std::nullopt;
    }
}

inline void dispatchPlaybackKey(ScenePlaybackBridge& playback, int key, int action,
                                const std::vector<AssetAnimation>& clips) {
    if (const auto command = playbackCommand(key, action)) playback.apply(*command, clips);
}
} // namespace azurerender
