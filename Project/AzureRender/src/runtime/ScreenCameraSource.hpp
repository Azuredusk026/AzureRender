#pragma once

#include "runtime/CameraTargetViews.hpp"
#include "render/features/screen_effects/ScreenFeatures.hpp"

namespace azurerender {
class Level;

// The runtime decides which authored effects need a secondary camera.
// The target service only receives requests, never a world or level.
struct ScreenCameraSource {
    static constexpr auto color = "screen-distortion";
    static constexpr VkExtent2D resolution{512, 288};

    static CameraTargetViews::Requests preload(const Level&);
    static CameraTargetViews::Requests collect(const ScreenEffectInputs&, const RenderCamera&, const RendererProfile&);
    static std::optional<ScreenSample> sample(const CameraTargetViews::Samples&);
};
} // namespace azurerender
