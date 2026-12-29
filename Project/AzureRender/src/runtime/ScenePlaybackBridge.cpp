#include "runtime/ScenePlaybackBridge.hpp"
#include "assets/GltfLoader.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/SceneFrameData.hpp"
#include "render/SceneRendererCapabilities.hpp"
#include <algorithm>
#include <string>

namespace azurerender {

ScenePlaybackSnapshot ScenePlaybackBridge::prepare(const SceneFrameData& frame,
                                                     const RendererSceneState* scene) const {
    auto next = state_;
    if (next.playing) next.seconds += frame.deltaSeconds;
    if (!scene || !scene->asset) return next;
    const auto count = scene->asset->animations.size();
    if (next.clip >= count) next.clip = 0;
    if (!count || frame.animations.empty()) return next;
    // Same instance order as pose presentation. The final primary instance
    // with a valid authored clip supplies the fallback for subsequent frames.
    for (auto it = scene->pickables.rbegin(); it != scene->pickables.rend(); ++it) {
        if (it->asset != scene->asset) continue;
        const auto sample = std::find_if(frame.animations.begin(), frame.animations.end(),
            [&](const auto& value) { return value.node == it->node; });
        if (sample != frame.animations.end() && sample->clip < count) {
            next.clip = sample->clip;
            break;
        }
    }
    return next;
}

void ScenePlaybackBridge::apply(Command command, const std::vector<AssetAnimation>& clips) {
    switch (command) {
    case Command::TogglePause:
        state_.playing = !state_.playing;
        return;
    case Command::Restart:
        restart();
        return;
    case Command::Previous:
    case Command::Next:
        if (clips.empty()) return;
        state_.clip = (state_.clip + (command == Command::Previous ? clips.size() - 1 : 1)) % clips.size();
        state_.seconds = 0;
        return;
    case Command::Describe:
        RuntimeDiagnostics::instance().print(
            "input", "Animation: " + (state_.clip < clips.size() ? clips[state_.clip].name : "none") +
                " index " + std::to_string(state_.clip) + " time " + std::to_string(state_.seconds) + "s " +
                (state_.playing ? "playing" : "paused"));
        return;
    }
}
} // namespace azurerender
