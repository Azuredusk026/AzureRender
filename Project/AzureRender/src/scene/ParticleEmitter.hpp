#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace azurerender::scene {

// One rigid draw node per slot. A positive rate selects continuous emission.
// Rate zero selects a finite burst train, repeated only when period > 0.
struct ParticleEmitter {
    using Vec3 = std::array<float, 3>;
    static constexpr const char* kTypeId = "azure.particle-emitter";
    static constexpr std::uint32_t kVersion = 1;
    bool enabled = true;
    bool prewarm = false;
    bool billboard = true;
    bool upright = false;
    bool alignDirection = false;
    // Consecutive rigid roots represent the frames of a single logical slot.
    int atlasFrames = 1;
    float atlasCycles = 1.F;
    int displacementClip = -1;
    // A continuous birth subemitter has one sub-pool per visible parent slot.
    std::string birthSource;
    int sourceSlots = 1;
    bool inheritSize = false;
    bool scalable = true;
    int seed = 1;
    std::string clockNode;
    float speed = 1.F;
    float delay = 0.F;
    float lifetime = 1.F;
    float lifetimeMin = 0.F; // Zero selects a fixed lifetime.
    float rate = 1.F;
    float period = 0.F;
    float interval = 1.F;
    int cycles = 1;
    int count = 1;

    // Rectangular source in the local right/up basis. A zero direction
    // selects spherical emission. Velocity is local. Both accelerations
    // default to local space. World forces are independent of orbital spin.
    Vec3 origin{};
    Vec3 extent{};
    Vec3 direction{0, -1, 0};
    Vec3 velocity{};
    Vec3 acceleration{};
    bool worldAcceleration = false;
    float speedMin = 0.F, speedMax = 0.F, spread = 0.F;
    float drag = 0.F, orbit = 0.F;
    float noise = 0.F, frequency = 1.F;
    float sizeMin = 1.F, sizeMax = 1.F;
    float spin = 0.F, spinWave = 0.F, spinCycles = 1.F;
    float tilt = 0.F, randomRoll = 0.F;
    float grow = 0.F, shrink = 0.F;
    float fadeIn = 0.F, fadeOut = 0.F;
    // Per-slot secondary phase drives the local mesh along each axis.
    Vec3 pulse{};
    float pulseHz = 0.F;

    // A child burst can inherit the end position of its ballistic parent.
    // Matching seed and launch index reproduce the same origin in each layer.
    float flight = 0.F;
    float launchRadius = 0.F;
    Vec3 launchVelocity{};
    Vec3 launchAcceleration{};
    Vec3 launchSpread{};
    int launches = 1;
};
} // namespace azurerender::scene
