#pragma once

#include "animation/FootPlant.hpp"

#include <cmath>

namespace azurerender::foot_plant {

// Inertialization can switch clip samples while the swing leg is still
// airborne. Load each moving ankle only for time in reach of the surface.
inline std::optional<FootPlantTarget> movingSupport(FootPlantState& state, const std::optional<Vector3>& point,
                                                   float confidence, double delta, float responseSeconds) {
    const float previous = state.weight;
    state = {};
    if (!point || confidence <= 0) return {};
    const float step = responseSeconds > 0 ? static_cast<float>(std::max(0., delta)) / responseSeconds : 1.F;
    state.weight = std::min({1.F, confidence, previous + step});
    if (state.weight <= 0) return {};
    state.planted = true;
    state.anchor = *point;
    return FootPlantTarget{state.anchor, state.weight * state.weight};
}

// Test the final markers against the probed tangent plane. An active IK
// lock alone does not guarantee that the foot could reach the ground.
inline bool soleTouches(const Vector3& surface, float clearance, const Vector3& normal,
                        const Vector3& heel, const Vector3& forefoot) {
    const auto gap = [&](const Vector3& point) {
        return std::abs(internal::dot(internal::subtract(point, surface), normal) - clearance * normal[1]);
    };
    return std::min(gap(heel), gap(forefoot)) < .035F;
}
} // namespace azurerender::foot_plant
