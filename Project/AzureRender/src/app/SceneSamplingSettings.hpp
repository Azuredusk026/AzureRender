#pragma once

#include "ecs/GameComponents.hpp"
#include "ecs/World.hpp"
#include "render/RenderSettings.hpp"
#include "runtime/EngineSettings.hpp"
#include <utility>

namespace azurerender {

// A missing, ambiguous or invalid request leaves the authored scale intact.
// Explicit registry layers are applied last, including an explicit 100%.
inline RenderSettings resolveSceneSamplingSettings(
    const SettingRegistry* registry, RenderSettings authored, const ecs::World* world) {
    const auto* requests = world ? world->findComponentArray<game::SceneSampling>() : nullptr;
    if (requests && requests->dense().size() == 1) {
        const auto scale = requests->dense().front().scalePercent;
        if (scale >= RenderSettings::kMinScalePercent && scale <= RenderSettings::kMaxScalePercent)
            authored.scalePercent = scale;
    }
    return registry ? resolveRenderSettings(*registry, std::move(authored)) : std::move(authored);
}

// Gameplay and editor callbacks may replace a scene after image acquisition.
// Keep its allocated scale for the rest of this frame and resample at the next boundary.
inline RenderSettings resolveAllocatedRenderSettings(
    const SettingRegistry* registry, const RenderSettings& authored, std::uint32_t allocatedScale) {
    auto settings = registry ? resolveRenderSettings(*registry, authored) : authored;
    settings.scalePercent = allocatedScale;
    return settings;
}

} // namespace azurerender
