#pragma once

#include "render/LinearMath.hpp"
#include <algorithm>

namespace azurerender {
using internal::Vector3;

// Translation along world -Y required to reach a lower target without stretching.
inline float requiredPelvisDrop(const Vector3& hip, const Vector3& knee, const Vector3& ankle,
                               const Vector3& target, float maximumDrop) {
    using namespace internal;
    const float reach = vectorLength(subtract(knee, hip)) + vectorLength(subtract(ankle, knee)) - 1e-5F;
    const auto offset = subtract(hip, target);
    const float heightSquared = reach*reach - offset[0]*offset[0] - offset[2]*offset[2];
    if (offset[1] <= 0 || heightSquared <= 0) return 0;
    return std::clamp(offset[1] - std::sqrt(heightSquared), 0.F, maximumDrop);
}

inline float smoothPelvisDrop(float current, float target, double delta, float responseSeconds) {
    return current + (target-current) * static_cast<float>(-std::expm1(-delta / responseSeconds));
}

} // namespace azurerender
