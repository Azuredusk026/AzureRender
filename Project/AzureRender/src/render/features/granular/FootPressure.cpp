#include "render/features/granular/SurfaceEvolution.hpp"

#include <algorithm>
#include <cmath>

namespace azurerender::granular {
namespace {
float ease(float t) {
    t = std::clamp(t, 0.F, 1.F);
    return t * t * (3.F - 2.F * t);
}

Vec2 center(const Vec4& segment) {
    return {segment[0] + .54F * (segment[2] - segment[0]),
            segment[1] + .54F * (segment[3] - segment[1])};
}

Footprint beginStep(const Vec4& segment, float toeRise, float speed, std::int64_t tick) {
    const float x = segment[2] - segment[0];
    const float z = segment[3] - segment[1];
    const float length = std::hypot(x, z);
    if (!(length > .005F)) return {};
    const auto p = center(segment);
    const Vec4 pose{p[0], p[1], x / length, z / length};

    // Shorter running stances favour a forefoot strike. A tilted shoe
    // overrides this bias, measured against the ground rather than world Y.
    const float run = ease((speed - 2.3F) / 2.6F);
    const float gait = .38F * ease(speed / 1.2F) - .56F * run;
    const float roll = std::clamp(gait + 14.F * toeRise, -.48F, .48F);
    const float seconds = .18F - .10F * run;
    return {pose, tick, static_cast<int>(std::round(seconds * stepsPerSecond)), roll};
}
} // namespace

Vec2 Footprint::pressure(std::int64_t tick) const {
    if (!loadingTicks || tick < start) return {};
    const float t = static_cast<float>(tick - start + 1) / loadingTicks;
    const float span = 1.F - std::abs(roll);
    return {ease((t - std::max(0.F, -roll)) / span),
            ease((t - std::max(0.F,  roll)) / span)};
}

void applyFootprints(EvolutionPush& push, const std::array<Footprint, 2>& prints, std::int64_t tick) {
    for (unsigned i = 0; i < prints.size(); ++i) {
        const auto& print = prints[i];
        if (!print.loadingTicks) continue;
        (i ? push.second : push.first) = print.pose;
        const auto load = print.pressure(tick);
        push.runners[2 * i] = load[0];
        push.runners[2 * i + 1] = load[1];
    }
}

void traceFootsteps(const scene::SurfaceContacts& contacts, Evolution& step) {
    auto& state = step.next;
    step.previousPrints = state.prints;
    const float release = step.passes / (.1F * stepsPerSecond);
    for (unsigned i = 0; i < contacts.soles.size(); ++i) {
        const auto& sole = contacts.soles[i];
        auto& print = state.prints[i];
        auto& shoe = state.shoes[i];
        const bool touching = state.grounded && sole.down;
        const auto previous = center(shoe.segment);
        if (touching) shoe.segment = {sole.heel[0], sole.heel[2], sole.forefoot[0], sole.forefoot[2]};
        if (!touching || state.sliding) {
            print = {};
            shoe.shifting = false;
        } else {
            // Blending to idle can move a foot without ever reporting lift.
            // Once the centre leaves the old tread, let that impression heal
            // and wait for a stable support before pressing a new one.
            const auto p = center(shoe.segment);
            if (print.loadingTicks && std::hypot(p[0] - print.pose[0], p[1] - print.pose[1]) > .17F) {
                print = {};
                shoe.shifting = true;
            }
            if (shoe.shifting && std::hypot(p[0] - previous[0], p[1] - previous[1]) <=
                                 .6F * step.passes / stepsPerSecond)
                shoe.shifting = false;
            if (!print.loadingTicks && !shoe.shifting)
                print = beginStep(shoe.segment, sole.toeRise, contacts.speed, state.tick);
        }
        const auto load = touching && state.sliding ? Vec2{1, 1} : print.pressure(state.tick);
        // Keep a short, continuous reveal when the contact signal drops.
        for (unsigned k = 0; k < load.size(); ++k)
            shoe.load[k] = std::max(load[k], shoe.load[k] - release);
    }
    if (!state.sliding) applyFootprints(step.push, state.prints, state.tick);
}
} // namespace azurerender::granular
