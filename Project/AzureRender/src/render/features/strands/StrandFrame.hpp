#pragma once

#include "render/features/strands/StrandGroom.hpp"
#include "scene/TransformMath.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace azurerender::strands {

struct History {
    double time{};
    std::uint64_t generation{};
    internal::Matrix4 model{};
    unsigned buffer{};
    bool valid{};
};

struct Step {
    History next;
    unsigned steps;
    bool reset;
};

// Fit one camera-relative range for the whole transparent layer. Independent
// per-object origins would give the back coat the same weight as the front.
struct DepthRange {
    float nearest = std::numeric_limits<float>::max();
    float farthest = 0.F;

    void include(const internal::Matrix4& mvp, const Vec4& root) {
        const float z = mvp[3] * root[0] + mvp[7] * root[1] + mvp[11] * root[2] + mvp[15];
        if (z <= 0.F) return;
        nearest = std::min(z, nearest);
        farthest = std::max(z, farthest);
    }
    std::array<float, 2> coefficients() const {
        const float span = farthest - nearest;
        if (span <= 1.e-5F) return {};
        return {nearest + .22F * span, 19.F / span};
    }
};

// A view may be recorded more than once before it submits. Only the owner of
// the completed submission moves the history cursor to this candidate.
inline Step advance(const History& prior, double now, std::uint64_t generation,
                    const internal::Matrix4& model) {
    if (!std::isfinite(now)) throw std::invalid_argument("Invalid guide clock");
    constexpr double rate = 120.;
    const double elapsed = now - prior.time;
    const bool reset = !prior.valid || generation != prior.generation || elapsed < -1.e-6 || elapsed > .1;
    const auto steps = reset ? 0U : static_cast<unsigned>(std::floor(std::max(0., elapsed * rate + .0001)));
    const double time = reset ? now : prior.time + steps / rate;
    return {{time, generation, steps || reset ? model : prior.model, 1U - prior.buffer, true}, steps, reset};
}

struct Parameters {
    internal::Matrix4 vp, model, previous;
    Vec4 eyeTime, viewport, sun, irradiance, rim, rimLight;
    Vec4 size, tint, tip, scattering, wind, brush;
    std::array<unsigned, 4> selection;
    Vec4 simulation;
    std::array<Vec4, 9> world;
};
static_assert(sizeof(Parameters) == 560);
} // namespace azurerender::strands
