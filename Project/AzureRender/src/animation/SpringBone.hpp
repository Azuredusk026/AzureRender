#pragma once

#include "render/LinearMath.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>
#include <stdexcept>

namespace azurerender {

inline constexpr double springBoneStepSeconds = 1.0 / 120.0;
inline constexpr double springBoneMaximumDelta = 0.1;

struct SpringBoneClock {
    double remainder = 0.0;

    template<class Step>
    unsigned advance(double delta, Step step) {
        if (!std::isfinite(delta) || delta < 0.0 || delta > springBoneMaximumDelta)
            throw std::invalid_argument("Invalid spring bone time step");
        if (delta == 0.0) return 0;
        const double total = remainder + delta;
        const auto count = static_cast<unsigned>((total + 1e-9) / springBoneStepSeconds);
        for (unsigned i = 0; i < count; ++i) {
            const double elapsed = (i + 1) * springBoneStepSeconds - remainder;
            step(static_cast<float>(std::clamp(elapsed / delta, 0.0, 1.0)));
        }
        remainder = std::max(0.0, total - count * springBoneStepSeconds);
        return count;
    }
};

struct SpringBoneCapsule {
    internal::Vector3 start, end;
    float radius = 0;
};

struct SpringBoneSettings {
    float stiffness = 55.F;
    float damping = 10.F;
    float inertia = .85F;
    float radius = .04F;
    internal::Vector3 gravity{0.F, -2.F, 0.F};
};

struct SpringBoneTail {
    internal::Vector3 current{}, previous{};
};

struct SpringBoneProjection {
    internal::Vector3 tail;
    float clearance;
    unsigned contacts;
};

namespace spring_bone {

inline internal::Vector3 perpendicular(const internal::Vector3& vector) {
    using namespace internal;
    if (dot(vector, vector) < 1e-10F) return {1,0,0};
    const auto unit = normalize(vector);
    const Vector3 reference = std::abs(unit[0]) < .5F ? Vector3{1,0,0} : Vector3{0,1,0};
    return normalize(cross(unit, reference));
}

inline internal::Vector3 closestPoint(const SpringBoneCapsule& capsule, const internal::Vector3& point) {
    using namespace internal;
    const auto segment = subtract(capsule.end, capsule.start);
    const auto lengthSquared = dot(segment, segment);
    if (lengthSquared <= 1e-10F) return capsule.start;
    const float t = std::clamp(dot(subtract(point,capsule.start), segment) / lengthSquared, 0.F, 1.F);
    return addVectors(capsule.start, scaleVector(segment, t));
}

inline float clearance(const SpringBoneCapsule& capsule, const internal::Vector3& point, float radius) {
    return internal::vectorLength(internal::subtract(point, closestPoint(capsule, point))) - capsule.radius - radius;
}

inline SpringBoneProjection project(internal::Vector3 point, const internal::Vector3& pivot,
    const internal::Vector3& rest, float radius, const std::vector<SpringBoneCapsule>& capsules) {
    using namespace internal;
    const auto restAxis = subtract(rest, pivot);
    const float length = vectorLength(restAxis);
    const auto restoreLength = [&](const Vector3& value) {
        const auto offset = subtract(value, pivot);
        const auto distance = vectorLength(offset);
        return distance > 1e-6F ? addVectors(pivot, scaleVector(offset, length / distance)) : rest;
    };
    point = restoreLength(point);
    unsigned contacts = 0;
    for (unsigned pass = 0; pass < 16; ++pass) {
        bool changed = false;
        for (const auto& capsule : capsules) {
            const auto nearest = closestPoint(capsule, point);
            const auto offset = subtract(point, nearest);
            const auto distance = vectorLength(offset);
            const float separation = radius + capsule.radius;
            if (distance >= separation - .00001F) continue;
            const auto tangent = cross(subtract(capsule.end, capsule.start), restAxis);
            const auto fallback = dot(tangent,tangent) > 1e-10F ? normalize(tangent) : perpendicular(restAxis);
            const auto normal = distance > 1e-6F ? scaleVector(offset, 1.F / distance) : fallback;
            const auto padded = separation + .00002F;
            auto projected = restoreLength(addVectors(nearest, scaleVector(normal,padded)));
            if (vectorLength(subtract(projected, point)) < 1e-6F) {
                const auto sideways = addVectors(normal,fallback);
                projected = restoreLength(addVectors(nearest, scaleVector(
                    dot(sideways,sideways) > 1e-10F ? normalize(sideways) : fallback, padded)));
            }
            point = projected;
            ++contacts;
            changed = true;
        }
        if (!changed) break;
    }
    float minimum = std::numeric_limits<float>::infinity();
    for (const auto& capsule : capsules) minimum = std::min(minimum, clearance(capsule, point, radius));
    return {point, minimum, contacts};
}

inline internal::Vector3 moveIntoFrame(const internal::Vector3& value, const internal::Matrix4& oldToNew, float inertia) {
    using namespace internal;
    return addVectors(value, scaleVector(subtract(transformPosition(oldToNew, value), value), inertia));
}

inline SpringBoneProjection integrate(SpringBoneTail& state, const internal::Vector3& pivot,
    const internal::Vector3& rest, const SpringBoneSettings& settings,
    const std::vector<SpringBoneCapsule>& capsules, const internal::Matrix4& oldToNew) {
    using namespace internal;
    constexpr float step = static_cast<float>(springBoneStepSeconds);
    const auto current = moveIntoFrame(state.current,oldToNew,settings.inertia);
    const auto previous = moveIntoFrame(state.previous,oldToNew,settings.inertia);
    const auto velocityStep = scaleVector(subtract(current, previous), std::exp(-settings.damping * step));
    const auto force = addVectors(scaleVector(subtract(rest, current), settings.stiffness), settings.gravity);
    auto result = project(addVectors(addVectors(current, velocityStep), scaleVector(force, step * step)),
                          pivot, rest, settings.radius, capsules);
    state = {result.tail, current};
    return result;
}

} // namespace spring_bone
} // namespace azurerender
