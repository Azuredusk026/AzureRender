#include "render/features/granular/SurfaceEvolution.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::granular {
namespace {
Vec4 imprint(const scene::SurfaceContacts::Sole& foot) {
    const float x = foot.forefoot[0] - foot.heel[0];
    const float z = foot.forefoot[2] - foot.heel[2];
    const float length = std::hypot(x, z);
    if (!(length > .005F)) return {};
    return {foot.heel[0] + x * .54F, foot.heel[2] + z * .54F, x / length, z / length};
}
} // namespace

Evolution evolve(const History& last, const SurfaceInput& input, const scene::GranularSurface& settings) {
    if (!std::isfinite(input.seconds) || input.seconds < 0 || input.seconds > 1.e10)
        throw std::invalid_argument("Surface simulation time outside supported range");
    for (const float coord : input.position)
        if (!std::isfinite(coord) || std::abs(coord) > 1.e5F)
            throw std::invalid_argument("Surface anchor outside supported range");
    Evolution result;
    auto& state = result.next;
    auto& push = result.push;
    const auto tick = std::llround(input.seconds * stepsPerSecond);
    // There are at most fifteen 60 Hz physics steps between two presentations.
    // Discard stale feedback after a seek or teleport instead of joining distant trails.
    const bool reset = last.tick < 0 || tick < last.tick || tick - last.tick > 30 ||
                       std::hypot(input.position[0] - last.position[0], input.position[1] - last.position[1]) > 4.F;
    state = reset ? History{} : last;
    if (tick == state.tick) return result;
    result.passes = reset ? 1U : static_cast<unsigned>(tick - last.tick);
    state.tick = tick;
    state.buffer = last.buffer ^ (result.passes & 1U);
    state.position = input.position;
    push.shift[2] = reset ? Reset : 0;
    push.shift[3] = resolution;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const float coordinate = input.position[axis];
        if (reset || std::abs(coordinate - state.center[axis]) > 2.F)
            state.center[axis] = static_cast<int>(std::round(coordinate));
        push.shift[axis] = reset ? 0 : (state.center[axis] - last.center[axis]) * cellsPerMeter;
        push.origin[axis] = static_cast<float>(state.center[axis] - windowRadius);
    }
    push.origin[2] = settings.smoothing;
    push.origin[3] = std::exp(-1.F / (stepsPerSecond * settings.recoverySeconds));
    push.depth = {settings.depth, 0.F, 1.F, 1.F / cellsPerMeter};
    const auto& contact = input.contacts;
    state.grounded = contact.grounded;
    state.landings = contact.landings;
    state.sliding = state.grounded && contact.motion.sliding && contact.speed > .35F;
    if (state.sliding && !reset && last.grounded) {
        push.shift[2] |= Groove;
        push.track = {last.position[0], last.position[1], state.position[0], state.position[1]};
    } else if (!reset && state.grounded && state.landings != last.landings && contact.impactSpeed > 1.F) {
        push.shift[2] |= Landing;
        push.track = {state.position[0], state.position[1], 0, 0};
        push.depth[1] = std::min(1.5F, contact.impactSpeed / 4.F);
    }
    for (unsigned i = 0; i != 2; ++i) {
        const auto& sole = contact.soles[i];
        state.planted[i] = state.grounded && !state.sliding && sole.down;
        if (state.planted[i] && (reset || !last.planted[i]))
            (i ? push.second : push.first) = imprint(sole);
    }
    const auto& motion = contact.motion;
    if (motion.pulseStrength > 0 && motion.pulseAge <= 1.6F) {
        const float radius = motion.pulseAge * (2.6F + 2.3F * motion.pulseStrength);
        const float falloff = std::clamp((1.6F - motion.pulseAge) / .38F, 0.F, 1.F);
        push.pulse = {motion.pulseCenter[0], motion.pulseCenter[1], radius, motion.pulseStrength * falloff};
        push.depth[2] += result.passes * 5.F / stepsPerSecond;
    }
    return result;
}

EvolutionPush Evolution::substep(unsigned index) const {
    if (index >= passes) throw std::out_of_range("Surface substep");
    auto data = push;
    if (index != 0) {
        data.shift[0] = data.shift[1] = 0;
        data.shift[2] &= ~Reset;
    }
    if (index + 1 != passes) {
        data.shift[2] &= Reset;
        data.first = data.second = data.pulse = {};
    }
    return data;
}

} // namespace azurerender::granular
