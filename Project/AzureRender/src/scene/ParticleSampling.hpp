#pragma once

#include "scene/ParticleEmitter.hpp"
#include "animation/QuaternionMath.hpp"
#include "foundation/LinearMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

namespace azurerender::scene::particles {
using Vec3 = ParticleEmitter::Vec3;
using Quat = std::array<float, 4>;
inline constexpr float tau = 6.28318530718F;

struct Birth {
    double age;
    std::uint32_t serial;
    std::uint32_t launch;
    float lifetime;
};

inline float random(std::uint32_t seed, std::uint32_t stream);

// Evaluate the newest birth assigned to this slot. There is no mutable
// simulation state to carry over on seek, pause or a hidden view.
inline std::optional<Birth> birth(const ParticleEmitter& e, double seconds, unsigned slot,
                                  unsigned capacity, unsigned tier) {
    if (!e.enabled || !capacity || slot >= capacity || !std::isfinite(seconds) || seconds < 0.)
        return {};
    const double t = seconds * e.speed - e.delay;
    if (!std::isfinite(t) || (t < 0. && !(e.prewarm && e.rate == 0.F && e.period > 0.F))) return {};
    const unsigned stride = e.scalable ? (tier == 0 ? 4U : tier == 1 ? 2U : 1U) : 1U;
    double age = 0.;
    std::uint32_t serial = slot, launch = 0;
    if (e.rate > 0) {
        if (slot % stride) return {};
        const double phase = std::fmod(t * e.rate, double(capacity));
        if (!std::isfinite(phase)) return {};
        const bool previous = phase < slot;
        if (previous && !e.prewarm && t * e.rate < capacity) return {};
        age = (phase + (previous ? capacity : 0U) - slot) / e.rate;
        const double cycle = std::floor(t * e.rate / capacity) - (previous ? 1. : 0.);
        serial += std::uint32_t(std::fmod(std::abs(cycle), 4294967296.)) * capacity;
        if (cycle < 0.) serial = std::uint32_t(slot) - capacity;
    } else {
        const auto groupSize = unsigned(e.count) * unsigned(e.launches);
        const unsigned group = slot / groupSize;
        const unsigned rank = e.count == 1 ? slot + unsigned(e.seed) : slot % unsigned(e.count);
        if (group >= unsigned(e.cycles) || rank % stride) return {};
        const double elapsed = t - double(group) * e.interval;
        if (elapsed < 0. && (!e.prewarm || e.period <= 0)) return {};
        age = e.period > 0.F ? std::fmod(elapsed, double(e.period)) : elapsed;
        if (age < 0.) age += e.period;
        launch = slot / unsigned(e.count);
    }
    const float lifetime = e.lifetimeMin > 0.F
        ? e.lifetimeMin + (e.lifetime - e.lifetimeMin) * random(unsigned(e.seed) + 2654435761U * serial, 23)
        : e.lifetime;
    if (age < 0. || age >= lifetime) return {};
    return Birth{age, serial, launch, lifetime};
}

inline float random(std::uint32_t seed, std::uint32_t stream) {
    std::uint32_t n = seed + 0x9e3779b9U * (stream + 1U);
    n ^= n >> 16U;
    n *= 0x7feb352dU;
    n ^= n >> 15U;
    n *= 0x846ca68bU;
    return float((n ^ (n >> 16U)) >> 8U) / 16777216.F;
}

inline Vec3 unit(Vec3 v, Vec3 fallback) {
    const auto length = internal::vectorLength(v);
    return length > 1e-6F ? internal::scaleVector(v, 1.F / length) : fallback;
}

inline Quat turn(unsigned axis, float angle) {
    Quat q{0, 0, 0, std::cos(angle * .5F)};
    q[axis] = std::sin(angle * .5F);
    return q;
}

inline unsigned atlasFrame(const ParticleEmitter& e, const Birth& b) {
    const double phase = b.age * e.atlasCycles / b.lifetime;
    return std::min(unsigned(e.atlasFrames - 1), unsigned((phase - std::floor(phase)) * e.atlasFrames));
}

// The asset's original forward axis is -Z after the basis conversion.
inline Quat along(const Vec3& direction) {
    const float w = 1.F - direction[2];
    if (w < 1.e-6F) return {0, 1, 0, 0};
    const float norm = std::sqrt(2.F * w);
    return {direction[1] / norm, -direction[0] / norm, 0.F, w / norm};
}

inline Vec3 localVector(const internal::Matrix4& inverse, const Vec3& v) {
    Vec3 result{};
    for (unsigned i = 0; i < 3; ++i)
        result[i] = inverse[i] * v[0] + inverse[4 + i] * v[1] + inverse[8 + i] * v[2];
    return result;
}

struct Accelerations {
    Vec3 motion, launch;
};

inline Accelerations localAccelerations(const ParticleEmitter& e, const internal::Matrix4& inverse) {
    if (!e.worldAcceleration) return {e.acceleration, e.launchAcceleration};
    return {localVector(inverse, e.acceleration), localVector(inverse, e.launchAcceleration)};
}

inline Quat facing(const internal::Matrix4& inverse, const Vec3& towardEye, const Vec3& cameraUp) {
    using namespace internal;
    const Vec3 front = unit(localVector(inverse, towardEye), {0,0,1});
    const float yaw = std::atan2(front[0], front[2]);
    const float pitch = -std::asin(std::clamp(front[1], -1.F, 1.F));
    const Vec3 right{std::cos(yaw), 0, -std::sin(yaw)};
    const auto up = localVector(inverse, cameraUp);
    const float roll = std::atan2(-dot(up, right), dot(up, cross(front, right)));
    return quaternionProduct(quaternionProduct(turn(1, yaw), turn(0, pitch)), turn(2, roll));
}

inline float ramp(float progress, float start, float end) {
    const float a = start > 0.F ? progress / start : 1.F;
    const float b = end > 0.F ? (1.F - progress) / end : 1.F;
    return std::clamp(std::min(a, b), 0.F, 1.F);
}

struct State {
    Vec3 translation{}, scale{};
    Quat rotation{};
    float opacity = 0.F;
};

inline State evaluate(const ParticleEmitter& e, const Birth& b, const Quat& basis,
                      const Accelerations& acceleration) {
    using namespace internal;
    const auto seed = std::uint32_t(e.seed) + 2654435761U * b.serial;
    const auto r = [seed](unsigned i) { return random(seed, i); };
    const float age = float(b.age), f = age / b.lifetime;
    const float phi = tau * r(0), y = 2.F * r(1) - 1.F;
    const float radius = std::sqrt(std::max(0.F, 1.F - y * y));
    const Vec3 sphere{radius * std::cos(phi), y, radius * std::sin(phi)};
    const auto forward = unit(e.direction, {0,0,1});
    const auto right = unit(cross(std::abs(forward[1]) > .999F ? Vec3{0,0,1} : Vec3{0,1,0}, forward), {1,0,0});
    const auto up = cross(forward, right);
    auto dir = vectorLength(e.direction) < 1e-6F ? sphere :
        unit(addVectors(scaleVector(forward, 1.F - e.spread), scaleVector(sphere, e.spread)), forward);
    const float speed = e.speedMin + (e.speedMax - e.speedMin) * r(2);
    const float distance = e.drag > 0.F ? -std::expm1(-e.drag * age) / e.drag : age;
    const float dx = (r(3) - .5F) * e.extent[0], dy = (r(4) - .5F) * e.extent[1];
    const float dz = (r(5) - .5F) * e.extent[2];
    Vec3 offset{};
    const auto parent = std::uint32_t(e.seed) + 2654435761U * b.launch;
    Vec3 origin = e.origin;
    if (e.launchRadius > 0.F) {
        const auto axis = unit(e.launchVelocity, {0,0,1});
        const auto tangent = unit(cross(std::abs(axis[1]) > .999F ? Vec3{0,0,1} : Vec3{0,1,0}, axis), {1,0,0});
        const float angle = tau * random(parent, 21);
        const float span = e.launchRadius * std::sqrt(random(parent, 22));
        origin = addVectors(origin, addVectors(scaleVector(tangent, std::cos(angle) * span),
                                               scaleVector(cross(axis, tangent), std::sin(angle) * span)));
    }
    State result;
    for (unsigned i = 0; i < 3; ++i) {
        const float jitter = (random(parent, 18 + i) * 2.F - 1.F) * e.launchSpread[i];
        const float t = e.flight > 0.F ? e.flight : age;
        result.translation[i] = origin[i] + (e.launchVelocity[i] + jitter + .5F * t * acceleration.launch[i]) * t;
        const float dv = .5F * age * acceleration.motion[i];
        offset[i] = dx * right[i] + dy * up[i] + dz * forward[i] + speed * distance * dir[i]
                  + (e.velocity[i] + (e.worldAcceleration ? 0.F : dv)) * age;
        if (e.worldAcceleration) result.translation[i] += dv * age;
        if (e.noise > 0.F) {
            const float phase = tau * r(6 + i);
            offset[i] += e.noise * (std::sin(phase + age * tau * e.frequency * (.75F + .5F * r(9 + i)))
                                    - std::sin(phase));
        }
    }
    if (e.orbit != 0.F) {
        const float s = std::sin(age * e.orbit), c = std::cos(age * e.orbit);
        offset = {offset[0] * c + offset[2] * s, offset[1], offset[2] * c - offset[0] * s};
    }
    result.translation = addVectors(result.translation, offset);
    const float size = (e.sizeMin + (e.sizeMax - e.sizeMin) * r(12)) * ramp(f, e.grow, e.shrink);
    const float wave = e.pulseHz > 0.F ? std::sin(tau * (age * e.pulseHz + r(13))) : 0.F;
    for (unsigned i = 0; i < 3; ++i)
        result.scale[i] = std::max(.0001F, size * (1.F + wave * e.pulse[i]));
    const float roll = (r(14) * 2.F - 1.F) * e.randomRoll + age * e.spin
                     + e.spinWave * std::sin(f * tau * e.spinCycles);
    const auto tilt = quaternionProduct(turn(0, (r(15) * 2.F - 1.F) * e.tilt),
                                        turn(1, (r(16) * 2.F - 1.F) * e.tilt));
    result.rotation = quaternionProduct(e.alignDirection ? along(dir) : basis,
                                        quaternionProduct(turn(2, roll), tilt));
    result.opacity = size > 0.F ? ramp(f, e.fadeIn, e.fadeOut) : 0.F;
    return result;
}

// Standalone sampling uses an identity model transform.
inline State evaluate(const ParticleEmitter& e, const Birth& b, const Quat& basis) {
    return evaluate(e, b, basis, {e.acceleration, e.launchAcceleration});
}
} // namespace azurerender::scene::particles
