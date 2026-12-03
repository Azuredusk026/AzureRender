#pragma once

#include "assets/GltfLoader.hpp"
#include "render/LinearMath.hpp"
#include <algorithm>
#include <optional>

namespace azurerender {
using internal::Matrix4;
using internal::Vector3;

struct FootPlantState {
    Vector3 anchor{};
    Vector3 releaseOffset{};
    float weight = 0;
    float releaseDuration = 0;
    bool planted = false;
    bool requireSwing = false;
};

struct FootPlantTarget {
    Vector3 position;
    float weight;
};

struct FootPlantSettings {
    float acquire = .62F;
    float release = .43F;
    float releaseSeconds = .075F;
    float overreachReleaseSeconds = 0;
    float maximumCorrection = .30F;
};

inline std::optional<FootPlantTarget> advanceFootPlant(FootPlantState& state,
    const Vector3& animated, const std::optional<Vector3>& surface, float support,
    bool grounded, double elapsed, const FootPlantSettings& settings = {}, bool settled = false,
    bool anchorInReach = true, const std::optional<Vector3>& resolvedAnchor = {}) {
    if (!grounded) {
        state = {};
        return {};
    }
    const bool wasPlanted = state.planted;
    const auto locked = resolvedAnchor.value_or(state.anchor);
    if (support < settings.release) {
        state.planted = false;
        state.requireSwing = false;
    }
    if (settled && state.weight == 0) state.requireSwing = false;
    const bool overreach = state.planted &&
        (!anchorInReach ||
         internal::vectorLength(internal::subtract(locked, animated)) > settings.maximumCorrection);
    if (overreach) {
        state.planted = false;
        state.requireSwing = true;
    }
    if (!state.planted && !state.requireSwing && state.weight == 0 && surface && support >= settings.acquire) {
        state.anchor = *surface;
        state.planted = true;
    }
    if (wasPlanted && !state.planted) {
        state.releaseOffset = internal::subtract(locked, animated);
        state.releaseDuration = overreach ? std::max(settings.releaseSeconds, settings.overreachReleaseSeconds)
                                          : settings.releaseSeconds;
    }
    if (state.planted) state.weight = 1.F;
    else if (state.weight > 0) state.weight = std::max(0.F, state.weight - static_cast<float>(elapsed) / state.releaseDuration);
    if (state.weight == 0) return {};
    const auto position = state.planted ? state.anchor : internal::addVectors(animated, state.releaseOffset);
    return FootPlantTarget{position, state.weight};
}

inline float footContactHeight(float start, float target, float elapsed, bool liftAtTouchdown) {
    if (liftAtTouchdown && target > start) return target;
    return start + (target - start) * std::clamp(elapsed / .07F, 0.F, 1.F);
}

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
    if (std::min({distance, a, b}) < 1e-5F) return {};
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

namespace foot_plant {
using Rotation = std::array<float, 4>;

inline Vector3 origin(const Matrix4& matrix) { return {matrix[12], matrix[13], matrix[14]}; }
inline Vector3 basis(const Matrix4& matrix, std::size_t column) {
    return {matrix[column*4], matrix[column*4+1], matrix[column*4+2]};
}

inline Vector3 untransformVector(const Matrix4& matrix, const Vector3& value) {
    using namespace internal;
    const auto x = basis(matrix, 0), y = basis(matrix, 1), z = basis(matrix, 2);
    const auto yz = cross(y, z);
    const float determinant = dot(x, yz);
    if (std::abs(determinant) < 1e-10F) throw std::invalid_argument("Singular foot plant transform");
    return {dot(value, yz) / determinant, dot(value, cross(z, x)) / determinant,
            dot(value, cross(x, y)) / determinant};
}

inline Vector3 untransformPoint(const Matrix4& matrix, const Vector3& point) {
    return untransformVector(matrix, internal::subtract(point, origin(matrix)));
}

inline bool canReachAnchor(const AssetPose& pose, const std::array<std::size_t,3>& joints,
    const Matrix4& model, const Vector3& anchor) {
    using namespace internal;
    const auto hip = origin(pose.nodeWorldMatrices[joints[0]]);
    const auto knee = origin(pose.nodeWorldMatrices[joints[1]]);
    const auto ankle = origin(pose.nodeWorldMatrices[joints[2]]);
    const float upper = vectorLength(subtract(knee,hip));
    const float lower = vectorLength(subtract(ankle,knee));
    const float distance = vectorLength(subtract(untransformPoint(model,anchor),hip));
    constexpr float tolerance = 1e-5F;
    return std::min({upper,lower,distance}) >= tolerance &&
        distance >= std::abs(upper-lower)-tolerance && distance <= upper+lower+tolerance;
}

inline Rotation multiply(const Rotation& a, const Rotation& b) {
    return {a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1], a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
            a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3], a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
}

inline Rotation between(const Vector3& source, const Vector3& destination) {
    using namespace internal;
    const auto a = normalize(source), b = normalize(destination);
    const float dotProduct = std::clamp(dot(a, b), -1.F, 1.F);
    if (dotProduct < -.99999F) {
        const auto axis = normalize(cross(a, std::abs(a[0]) < .8F ? Vector3{1, 0, 0} : Vector3{0, 1, 0}));
        return {axis[0], axis[1], axis[2], 0};
    }
    const auto axis = cross(a, b);
    const float scale = std::sqrt(2 * (1 + dotProduct));
    return {axis[0] / scale, axis[1] / scale, axis[2] / scale, scale / 2};
}

inline Vector3 rotate(const Rotation& q, const Vector3& vector) {
    using namespace internal;
    const Vector3 axis{q[0], q[1], q[2]};
    const auto t = scaleVector(cross(axis, vector), 2);
    return addVectors(vector, addVectors(scaleVector(t, q[3]), cross(axis, t)));
}

inline void aim(const LoadedAsset& asset, AssetPose& pose, std::size_t node,
    const Vector3& from, const Vector3& to) {
    const auto parent = asset.nodes[node].parent;
    const auto a = parent < 0 ? from : untransformVector(pose.nodeWorldMatrices[parent], from);
    const auto b = parent < 0 ? to : untransformVector(pose.nodeWorldMatrices[parent], to);
    pose.local[node].rotation = multiply(between(a, b), pose.local[node].rotation);
    resolveAssetPose(asset, pose);
}

// World-space axes captured at touchdown keep the planted sole from rotating
// with the character root. The same bones resume the sampled swing on release.
inline void alignAnkle(const LoadedAsset& asset, AssetPose& pose, std::size_t index,
    const Matrix4& model, const std::array<Vector3, 2>& anchorAxes, float weight) {
    using namespace internal;
    const auto parent = asset.nodes[index].parent;
    const auto parentWorld = internal::multiply(model, pose.nodeWorldMatrices[parent]);
    const auto ankleWorld = internal::multiply(model, pose.nodeWorldMatrices[index]);
    const auto blend = [weight](const Vector3& source, const Vector3& target) {
        const auto axis = addVectors(scaleVector(normalize(source), 1-weight), scaleVector(target, weight));
        return vectorLength(axis) > 1e-5F ? axis : target;
    };
    const auto currentX = normalize(untransformVector(parentWorld, basis(ankleWorld, 0)));
    const auto desiredX = normalize(untransformVector(parentWorld, blend(basis(ankleWorld, 0), anchorAxes[0])));
    const auto first = between(currentX, desiredX);
    const auto currentY = rotate(first, normalize(untransformVector(parentWorld, basis(ankleWorld, 1))));
    auto desiredY = untransformVector(parentWorld, blend(basis(ankleWorld, 1), anchorAxes[1]));
    desiredY = subtract(desiredY, scaleVector(desiredX, dot(desiredX, desiredY)));
    if (vectorLength(desiredY) < 1e-5F) return;
    // Twist about the aligned X axis, including when the two Y axes are opposite.
    const float halfTwist = .5F*std::atan2(dot(desiredX,cross(currentY,desiredY)),dot(currentY,desiredY));
    const auto twistAxis = scaleVector(desiredX,std::sin(halfTwist));
    const Rotation twist{twistAxis[0],twistAxis[1],twistAxis[2],std::cos(halfTwist)};
    pose.local[index].rotation = multiply(twist, multiply(first, pose.local[index].rotation));
    resolveAssetPose(asset, pose);
}

inline bool constrainLeg(const LoadedAsset& asset, AssetPose& pose, const std::array<std::size_t,3>& joints,
    const Matrix4& model, const FootPlantTarget& target, const std::array<Vector3,2>& axes) {
    using namespace internal;
    const auto [hip, knee, ankle] = joints;
    const auto hipPoint = origin(pose.nodeWorldMatrices[hip]);
    const auto kneePoint = origin(pose.nodeWorldMatrices[knee]);
    const auto anklePoint = origin(pose.nodeWorldMatrices[ankle]);
    const auto localAnchor = untransformPoint(model, target.position);
    const auto desired = addVectors(anklePoint, scaleVector(subtract(localAnchor, anklePoint), target.weight));
    const auto solution = solveTwoBoneKnee(hipPoint, kneePoint, anklePoint, desired);
    if (!solution) return false;
    aim(asset, pose, hip, subtract(kneePoint, hipPoint), subtract(solution->knee, hipPoint));
    const auto movedKnee = origin(pose.nodeWorldMatrices[knee]);
    aim(asset, pose, knee, subtract(origin(pose.nodeWorldMatrices[ankle]), movedKnee), subtract(solution->ankle, movedKnee));
    alignAnkle(asset, pose, ankle, model, axes, target.weight);
    return true;
}
}
}
