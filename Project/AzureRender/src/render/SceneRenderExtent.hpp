#pragma once

#include "RenderSettings.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>

namespace azurerender {

struct SceneRenderExtent {
    std::uint32_t width;
    std::uint32_t height;
};

// The logical output and the UI stay at the caller's extent. Round each scaled
// axis to the nearest pixel (ties up) before applying the 2x SSAA grid.
// Temporal and multisample targets use the same pixel grid as the scene.
// Zero deviceLimit means that the device limit is checked by the allocator's caller.
[[nodiscard]] inline SceneRenderExtent resolveSceneRenderExtent(
    std::uint32_t width, std::uint32_t height, const RenderSettings& settings,
    std::uint32_t deviceLimit = 0) {
    if (!width || !height)
        throw std::invalid_argument("Scene rendering needs a nonempty output");
    if (settings.scalePercent < RenderSettings::kMinScalePercent ||
        settings.scalePercent > RenderSettings::kMaxScalePercent)
        throw std::invalid_argument("Scene scale must be within 35..100 percent");
    if (settings.antiAliasing > 4)
        throw std::invalid_argument("Unknown anti-aliasing quality");
    const auto limit = deviceLimit ? deviceLimit : (std::numeric_limits<std::uint32_t>::max)();
    const auto axis = [&](std::uint32_t pixels) {
        const std::uint64_t rounded = (std::uint64_t{pixels} * settings.scalePercent + 50) / 100;
        const auto physical = (rounded ? rounded : 1) * (settings.antiAliasing == 2 ? 2U : 1U);
        if (pixels > limit || physical > limit)
            throw std::invalid_argument("Output or scene extent exceeds device image limit");
        return static_cast<std::uint32_t>(physical);
    };
    return {axis(width), axis(height)};
}

} // namespace azurerender
