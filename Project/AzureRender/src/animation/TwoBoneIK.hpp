#pragma once

#include "render/LinearMath.hpp"
#include <algorithm>
#include <cmath>
#include <optional>

namespace azurerender {
using internal::Vector3;

struct TwoBoneKnee {
    Vector3 knee;
    Vector3 ankle;
};

inline std::optional<TwoBoneKnee> solveTwoBoneKnee(const Vector3& hip, const Vector3& knee,
    const Vector3& ankle, const Vector3& target) {
    using namespace internal;
    const auto upper = subtract(knee, hip);
    const auto lower = subtract(ankle, knee);
    const float a = vectorLength(upper), b = vectorLength(lower);
    const auto reach = subtract(target, hip);
    const float distance = vectorLength(reach);
    if (!(std::min({distance, a, b}) > 1e-5F) || !std::isfinite(distance + a + b)) return {};
    const auto axis = scaleVector(reach, 1 / distance);
    auto bend = subtract(upper, scaleVector(axis, dot(upper, axis)));
    if (vectorLength(bend) < 1e-5F)
        bend = cross(axis, std::abs(axis[0]) < .8F ? Vector3{1, 0, 0} : Vector3{0, 0, 1});
    const float span = std::clamp(distance, std::abs(a - b) + 1e-5F, a + b - 1e-5F);
    const float along = (a*a - b*b + span*span) / (2 * span);
    const float offset = std::sqrt(std::max(0.F, a*a - along*along));
    return TwoBoneKnee{
        addVectors(hip, addVectors(scaleVector(axis, along), scaleVector(normalize(bend), offset))),
        addVectors(hip, scaleVector(axis, span))};
}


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
