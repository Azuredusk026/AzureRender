#pragma once

#include "animation/QuaternionMath.hpp"
#include "assets/GltfLoader.hpp"
#include "render/LinearMath.hpp"
#include <ozz/animation/runtime/ik_aim_job.h>
#include <ozz/animation/runtime/ik_two_bone_job.h>
#include <ozz/base/maths/simd_quaternion.h>
#include <algorithm>

namespace azurerender::ozz_leg {

using internal::Matrix4;
using internal::Vector3;

inline ozz::math::Float4x4 matrix(const Matrix4& columns) {
    using ozz::math::simd_float4::LoadPtrU;
    return {{LoadPtrU(columns.data()), LoadPtrU(columns.data()+4),
             LoadPtrU(columns.data()+8), LoadPtrU(columns.data()+12)}};
}

inline ozz::math::SimdFloat4 vector(const Vector3& value) {
    return ozz::math::simd_float4::Load3PtrU(value.data());
}

inline std::optional<Vector3> direction(const ozz::math::SimdFloat4& value) {
    using namespace ozz::math;
    const float length = GetX(Length3Sqr(value));
    if (!std::isfinite(length) || length < 1e-10F) return {};
    alignas(16) std::array<float, 4> scalars;
    StorePtr(value * simd_float4::Load1(1.F/std::sqrt(length)), scalars.data());
    return Vector3{scalars[0],scalars[1],scalars[2]};
}

struct Axes {
    Vector3 kneeAxis, footForward, footUp;
};

// Bind in the reference orientation. The knee hinge must be expressed locally;
// two independently authored rigs need not use the same local axis or sign.
inline std::optional<Axes> calibrate(const AssetPose& bind, const std::array<std::size_t, 3>& chain,
                                    const Vector3& sharedForward) {
    using namespace ozz::math;
    const auto hip = matrix(bind.nodeWorldMatrices.at(chain[0]));
    const auto knee = matrix(bind.nodeWorldMatrices.at(chain[1]));
    const auto foot = matrix(bind.nodeWorldMatrices.at(chain[2]));
    SimdInt4 kneeInvertible, footInvertible;
    const auto kneeInverse = Invert(knee,&kneeInvertible);
    const auto footInverse = Invert(foot,&footInvertible);
    if (!AreAllTrue1(kneeInvertible) || !AreAllTrue1(footInvertible)) return {};
    const auto forward = vector(sharedForward);
    const auto kneeAxis = direction(TransformVector(kneeInverse, Cross3(foot.cols[3]-hip.cols[3], forward)));
    const auto footForward = direction(TransformVector(footInverse,forward));
    const auto footUp = direction(TransformVector(footInverse,simd_float4::y_axis()));
    if (!kneeAxis || !footForward || !footUp) return {};
    return Axes{*kneeAxis,*footForward,*footUp};
}

inline void correct(AssetNodePose& joint, const ozz::math::SimdQuaternion& correction) {
    std::array<float, 4> delta;
    ozz::math::StorePtrU(correction.xyzw, delta.data());
    joint.rotation = quaternionProduct(joint.rotation, delta);
}

struct Target {
    Vector3 ankle;
    Vector3 kneePole;
    Vector3 kneeAxis;
    float weight;
    float soften;
};

// Positions and the pole are in model space. The knee axis is local to the
// middle joint, with positive rotation opening the hinge.
inline bool reach(AssetPose& pose, const std::array<std::size_t, 3>& chain, const Target& target) {
    using namespace ozz::math;
    const auto hip = matrix(pose.nodeWorldMatrices.at(chain[0]));
    const auto knee = matrix(pose.nodeWorldMatrices.at(chain[1]));
    const auto ankle = matrix(pose.nodeWorldMatrices.at(chain[2]));
    const auto axis = vector(target.ankle)-hip.cols[3];
    if (ozz::math::GetX(ozz::math::Length3Sqr(ozz::math::Cross3(axis,vector(target.kneePole)))) < 1e-10F)
        return false;
    const float upper = GetX(Length3(knee.cols[3]-hip.cols[3]));
    const float lower = GetX(Length3(ankle.cols[3]-knee.cols[3]));
    if (std::min(upper,lower)<=1e-5F) return false;
    const float limit = upper+lower-1e-5F;
    const float distance = GetX(Length3(axis));
    ozz::math::SimdQuaternion start, middle;
    ozz::animation::IKTwoBoneJob job;
    // Keep a small flexion margin at full extension. Ozz computes the bend.
    job.target = distance>limit ? hip.cols[3]+axis*simd_float4::Load1(limit/distance) : vector(target.ankle);
    job.pole_vector = vector(target.kneePole);
    job.mid_axis = vector(target.kneeAxis);
    job.weight = target.weight;
    job.soften = target.soften;
    job.start_joint = &hip;
    job.mid_joint = &knee;
    job.end_joint = &ankle;
    job.start_joint_correction = &start;
    job.mid_joint_correction = &middle;
    if (!job.Run()) return false;
    correct(pose.local.at(chain[0]),start);
    correct(pose.local.at(chain[1]),middle);
    return true;
}

// The caller refreshes the hierarchy after reach(). Aim uses the ankle's
// model-space matrix from that refreshed pose.
inline bool orient(AssetPose& pose, std::size_t ankle, const Vector3& localForward,
                   const Vector3& localUp, const Vector3& forward, const Vector3& normal, float weight) {
    using namespace ozz::math;
    auto joint = matrix(pose.nodeWorldMatrices.at(ankle));
    ozz::math::SimdQuaternion delta;
    ozz::animation::IKAimJob job;
    job.joint = &joint;
    job.target = joint.cols[3]+vector(forward);
    job.forward = vector(localForward);
    job.up = vector(localUp);
    job.pole_vector = vector(normal);
    job.weight = weight;
    job.joint_correction = &delta;
    const auto currentUp = direction(TransformVector(joint,job.up));
    if (currentUp && internal::dot(*currentUp,normal)<-.95F) {
        // Point both axes through an intermediate orientation so neither aim
        // has to infer the sign of a near-180-degree roll.
        const auto normalPole = job.pole_vector;
        job.pole_vector = Cross3(vector(forward),normalPole);
        job.weight = 1.F;
        if (!job.Run()) return false;
        const auto first = delta;
        joint = joint * Float4x4::FromQuaternion(first.xyzw);
        job.pole_vector = normalPole;
        if (!job.Run()) return false;
        delta = first * delta;
        auto correction = delta.xyzw;
        if (GetW(correction)<0) correction=-correction;
        delta.xyzw = Normalize4(Lerp(simd_float4::w_axis(),correction,simd_float4::Load1(weight)));
        correct(pose.local.at(ankle),delta);
        return true;
    }
    if (!job.Run()) return false;
    correct(pose.local.at(ankle),delta);
    return true;
}

} // namespace azurerender::ozz_leg
