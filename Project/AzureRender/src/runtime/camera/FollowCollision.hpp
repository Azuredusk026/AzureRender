#pragma once

#include "render/LinearMath.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace azurerender::camera_collision {
using Vector = std::array<float, 3>;

inline bool clearsFollowCapsule(const Vector& from, const Vector& to, float halfHeight, float radius) {
    using namespace internal;
    const auto travel = subtract(to, from);
    const auto gapSquared = [&](float t) {
        auto point = addVectors(from, scaleVector(travel, std::clamp(t, 0.F, 1.F)));
        point[1] -= std::clamp(point[1], -halfHeight, halfHeight);
        return dot(point, point);
    };
    float closest = std::min(gapSquared(0.F), gapSquared(1.F));
    const float horizontalSquared = travel[0] * travel[0] + travel[2] * travel[2];
    if (horizontalSquared > 0.F) {
        const float projection = -(from[0] * travel[0] + from[2] * travel[2]);
        closest = std::min(closest, gapSquared(projection / horizontalSquared));
    }
    const float travelSquared = dot(travel, travel);
    if (travelSquared > 0.F) {
        const float projection = -dot(from, travel);
        const float cap = halfHeight * travel[1];
        closest = std::min({closest, gapSquared((projection + cap) / travelSquared),
                           gapSquared((projection - cap) / travelSquared)});
    }
    return closest >= radius * radius;
}

// Probe outward from the requested direction. Adjacent samples span roughly
// one lens radius at the capsule boundary. Refine the first feasible arc on
// each side and prefer the shorter lens path if the angular costs coincide.
template<class Project, class Feasible>
std::optional<Vector> findClearOrbit(float radius, float lensRadius, const Vector& previous,
                                     const Project& project, const Feasible& feasible) {
    using namespace internal;
    const float spacing = std::atan2(lensRadius, radius + lensRadius);
    const auto intervals = std::min(24.F, std::ceil(std::acos(-1.F) / spacing));
    const float step = 180.F / intervals;
    for (int i = 1; i <= static_cast<int>(intervals); ++i) {
        std::optional<Vector> best;
        float bestAngle = 180.F;
        for (const float sign : {-1.F, 1.F}) {
            float low = step * (i - 1), high = step * i;
            auto point = project(sign * high);
            if (!feasible(point)) continue;
            for (int n = 0; n < 7; ++n) {
                const float middle = .5F * (low + high);
                const auto trial = project(sign * middle);
                if (feasible(trial)) {
                    high = middle;
                    point = trial;
                } else {
                    low = middle;
                }
            }
            if (!best || high < bestAngle ||
                (high == bestAngle && vectorLength(subtract(point, previous)) <
                                     vectorLength(subtract(*best, previous)))) {
                best = point;
                bestAngle = high;
            }
        }
        if (best) return best;
    }
    return std::nullopt;
}
} // namespace azurerender::camera_collision
