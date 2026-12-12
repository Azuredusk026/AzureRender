#pragma once

#include "animation/InertializationRequest.hpp"
#include "assets/GltfLoader.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender {

// One evaluator per skeleton. Velocities come from the last two displayed
// local poses, including any unfinished transition. No source clip is needed.
class PoseInertializer {
    using Vec = std::array<float, 3>;
    using Quat = std::array<float, 4>;
    struct Residual {
        AssetNodePose start;
        Vec linear{}, angular{}, scaleRate{}, previousArc{};
    };
    std::vector<AssetNodePose> older_, last_;
    std::vector<Residual> residuals_;
    const LoadedAsset* asset_ = nullptr;
    double elapsed_ = 0, lastDelta_ = 0;
    std::uint64_t generation_ = 0;

    static Quat product(const Quat& a, const Quat& b) {
        Quat q{
            a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
            a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
            a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
            a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
        const float norm = std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
        if (!(norm > 1e-8F)) throw std::invalid_argument("Invalid pose rotation");
        for (auto& value : q) value /= norm;
        return q;
    }

    static float length(Vec v) { return std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]); }

    static Vec difference(Quat to, Quat from, Vec prior = {}) {
        const auto q = product(to, {-from[0],-from[1],-from[2],from[3]});
        const float s = length({q[0],q[1],q[2]});
        if (s < 1e-8F) return {};
        constexpr float tau = 6.28318530718F;
        float angle = 2.F * std::atan2(s, q[3]);
        // Unwrap a moving target across pi, independent of quaternion signs.
        const float along = (q[0]*prior[0]+q[1]*prior[1]+q[2]*prior[2])/s;
        angle += tau * std::round((along-angle)/tau);
        return {q[0]*angle/s,q[1]*angle/s,q[2]*angle/s};
    }

    static Quat rotate(Quat q, Vec axis, float weight) {
        const float n = length(axis);
        if (n < 1e-8F) return q;
        const float angle = .5F * weight * n;
        const float k = std::sin(angle)/n;
        return product({axis[0]*k,axis[1]*k,axis[2]*k,std::cos(angle)}, q);
    }

    void interrupt(InertializationRequest request) {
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

public:
    void reset() { *this = {}; }
    bool active() const noexcept { return !residuals_.empty(); }

    void apply(const LoadedAsset& asset, AssetPose& pose, InertializationRequest request, double delta) {
        if (!std::isfinite(delta) || delta < 0 || !std::isfinite(request.duration) ||
            request.duration < 0 || request.duration > 10 || pose.local.size() != asset.nodes.size())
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
                r.previousArc = difference(dst.rotation,r.start.rotation,r.previousArc);
                dst.rotation = rotate(rotate(r.start.rotation,r.previousArc,w), r.angular,v);
                for (unsigned j = 0; j < 3; ++j) {
                    dst.translation[j] = (1-w)*r.start.translation[j] + w*dst.translation[j] + v*r.linear[j];
                    dst.scale[j] = (1-w)*r.start.scale[j] + w*dst.scale[j] + v*r.scaleRate[j];
                }
            }
            resolveAssetPose(asset,pose);
        }
        if (delta > 0) {
            older_.swap(last_);
            lastDelta_ = delta;
        }
        last_ = pose.local;
    }
};
} // namespace azurerender
