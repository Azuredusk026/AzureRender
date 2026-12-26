#include "animation/PoseInertializer.hpp"
#include "render/RenderContext.hpp"
#include <ozz/base/maths/quaternion.h>
#include <cmath>
#include <stdexcept>

namespace azurerender {
namespace {
using namespace ozz::math;

Quaternion rotation(const std::array<float, 4>& q) {
    return Quaternion(q[0], q[1], q[2], q[3]);
}

// Keep the signed arc continuous even for sub-milliradian velocity samples.
std::array<float, 3> difference(const std::array<float, 4>& to, const std::array<float, 4>& from,
                                std::array<float, 3> prior = {}) {
    auto q = rotation(to) * Conjugate(rotation(from));
    if (q.w < 0) q = -q;
    const Float3 axis(q.x, q.y, q.z);
    const float s = Length(axis);
    if (s < 1e-8F) {
        if (!(std::abs(q.w) > 1e-8F)) throw std::invalid_argument("Invalid pose rotation");
        return {};
    }
    constexpr float tau = 6.28318530718F;
    float angle = 2.F * std::atan2(s, q.w);
    const float along = Dot(axis, Float3(prior[0], prior[1], prior[2])) / s;
    angle += tau * std::round((along - angle) / tau);
    return {q.x * angle / s, q.y * angle / s, q.z * angle / s};
}

std::array<float, 4> rotate(std::array<float, 4> q, std::array<float, 3> arc, float weight) {
    const Float3 axis(arc[0], arc[1], arc[2]);
    const float n = Length(axis);
    if (n < 1e-8F || weight == 0) return q;
    const auto out = Normalize(Quaternion::FromAxisAngle(axis / n, weight * n) * rotation(q));
    return {out.x, out.y, out.z, out.w};
}
}

void PoseInertializer::interrupt(InertializationRequest request) {
    generation_ = request.generation;
    elapsed_ = 0;
    residuals_.clear();
    if (request.duration <= 0 || last_.empty()) return;
    residuals_.resize(last_.size());
    const float rate = lastDelta_ > 1e-7 ? static_cast<float>(1 / lastDelta_) : 0;
    for (std::size_t i = 0; i < last_.size(); ++i) {
        auto& r = residuals_[i];
        r.start = last_[i];
        if (older_.empty()) continue;
        r.angular = difference(last_[i].rotation, older_[i].rotation);
        for (unsigned j = 0; j < 3; ++j) {
            r.angular[j] *= rate;
            r.linear[j] = (last_[i].translation[j] - older_[i].translation[j])*rate;
            r.scaleRate[j] = (last_[i].scale[j] - older_[i].scale[j])*rate;
        }
    }
}

void PoseInertializer::apply(const LoadedAsset& asset, AssetPose& pose, InertializationRequest request, double delta,
                            const std::vector<LayerTransformTracks>* tracks) {
    if (!std::isfinite(delta) || delta < 0 || !std::isfinite(request.duration) ||
        request.duration < 0 || request.duration > 10 || pose.local.size() != asset.nodes.size() ||
        (tracks && tracks->size() != pose.local.size()))
        throw std::invalid_argument("Invalid inertial pose input");
    if (!request.enabled) { reset(); return; }
    if (asset_ != &asset || (!last_.empty() && last_.size() != pose.local.size())) {
        reset();
        asset_ = &asset;
    }
    if (generation_ != request.generation) interrupt(request);
    elapsed_ += delta;
    if (elapsed_ >= request.duration) residuals_.clear();
    if (active()) {
        // Quintic Hermite envelope. The initial derivative is the displayed
        // velocity. At completion both value and derivative match the live target.
        const float t = static_cast<float>(elapsed_ / request.duration);
        const float w = t*t*t*(10.F + t*(-15.F + 6.F*t));
        const float v = static_cast<float>(elapsed_) * (1-t)*(1-t)*(1-t)*(1+3*t);
        for (std::size_t i = 0; i < pose.local.size(); ++i) {
            if (asset.nodes[i].usesMatrix) continue;
            auto& dst = pose.local[i];
            auto& r = residuals_[i];
            if (!tracks || (*tracks)[i].rotation) {
                r.previousArc = difference(dst.rotation,r.start.rotation,r.previousArc);
                dst.rotation = rotate(rotate(r.start.rotation,r.previousArc,w), r.angular,v);
            }
            for (unsigned j = 0; j < 3; ++j) {
                if (!tracks || (*tracks)[i].translation)
                    dst.translation[j] = (1-w)*r.start.translation[j] + w*dst.translation[j] + v*r.linear[j];
                if (!tracks || (*tracks)[i].scale)
                    dst.scale[j] = (1-w)*r.start.scale[j] + w*dst.scale[j] + v*r.scaleRate[j];
            }
        }
        if (!tracks) resolveAssetPose(asset,pose);
    }
    if (delta > 0) {
        older_.swap(last_);
        lastDelta_ = delta;
    }
    last_ = pose.local;
}

AssetPose GraphLayerHistory::sample(const LoadedAsset& asset, const NodeAnimationFrame& frame,
                                    const PreparedAssetAnimations* prepared, InertializationRequest inertia, double delta) {
    auto pose = sampleAnimationBlend(asset, frame.samples, prepared);
    layers_.resize(1 + frame.clipLayers.size());
    layers_.front().apply(asset, pose, inertia, delta);
    for (std::size_t i = 0; i < frame.clipLayers.size(); ++i) {
        const auto& layer = frame.clipLayers[i];
        applyAnimationGraphLayer(asset, pose, layer, prepared, &tracks_);
        layers_[i + 1].apply(asset, pose, {inertia.enabled, layer.generation, layer.interruptionSeconds}, delta, &tracks_);
    }
    resolveAssetPose(asset, pose);
    return pose;
}
} // namespace azurerender
