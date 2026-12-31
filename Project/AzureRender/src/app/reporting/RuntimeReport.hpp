#pragma once

#include <nlohmann/json_fwd.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace azurerender {
class ISceneRenderer;
class PresentationRuntime;
class SettingRegistry;
class ViewSampling;
struct MainLightShadowLayout;
struct RenderSettings;
struct RuntimeServices;
struct SceneDocument;
struct SceneUpscalingHistory;
struct ScreenStatus;

namespace reporting {
// Synchronous, borrowed inputs. The scene belongs to the selected frontend.
// Playback counters describe the session, not the final frame alone.
struct SessionTotals {
    std::uint64_t uiDraws, animationFrames, audioStarts;
    const std::vector<std::string>& errors;
};

struct ViewSummary {
    const ISceneRenderer* renderer;
    const SettingRegistry& registry;
    const RenderSettings& effective;
    const ViewSampling& sampling;
    const SceneUpscalingHistory& upscaling;
    const ScreenStatus& screen;
    const MainLightShadowLayout& shadow;
    bool sharedLighting;
};

nlohmann::json session(const SceneDocument&, const RuntimeServices&, const PresentationRuntime*, SessionTotals);
void appendView(nlohmann::json&, const ViewSummary&);
} // namespace reporting
} // namespace azurerender
