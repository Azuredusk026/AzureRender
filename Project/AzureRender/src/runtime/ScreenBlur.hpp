#pragma once

#include "ecs/World.hpp"
#include "render/features/lens/ScreenLensSettings.hpp"

#include <algorithm>

namespace azurerender {

struct ScreenBlur {
    static constexpr const char* kTypeId = "azure.screen-blur";
    float radius = 0.F;
    float weight = 0.F;
};

// A global transition temporarily replaces depth-dependent focus. The frame
// owns the selected settings, so removing the last source restores the lens.
inline bool applyScreenBlur(const ecs::World* world, ScreenLensSettings& frameLens) {
    const auto* sources = world ? world->findComponentArray<ScreenBlur>() : nullptr;
    if (!sources) return false;
    float radius = 0.F;
    for (const auto& source : sources->dense())
        radius = std::max(radius, source.radius * source.weight);
    if (radius <= 0.F) return false;
    frameLens.radius = radius;
    return true;
}

} // namespace azurerender
