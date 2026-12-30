#pragma once

#include <array>
#include <cstdint>

namespace azurerender::scene {

// Transient control signals in metres and seconds. An opt-in movement system
// owns these on the actor. A release retains its origin as the actor moves.
struct SurfaceMotion {
    bool sliding = false;
    float charge = 0;
    float pulseStrength = 0;
    float pulseAge = 0;
    std::array<float, 2> pulseCenter{};
};

// One immutable presentation sample. The heel and forefoot are transformed
// by the actual post-IK ankle, not by an independent gait clock.
struct SurfaceContacts {
    struct Sole {
        std::array<float, 3> heel{}, forefoot{};
        bool down = false;
        float toeRise = 0; // signed forefoot height relative to heel on the support plane, metres
    };
    SurfaceMotion motion;
    std::array<Sole, 2> soles{};
    bool grounded = false;
    float speed = 0;
    std::uint64_t landings = 0;
    float impactSpeed = 0;
};

} // namespace azurerender::scene
