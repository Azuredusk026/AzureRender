#pragma once

#include <array>

namespace azurerender::game {
enum class MovementPhase { Grounded, JumpTakeoff, Airborne, Landing, SlopeSlide };

// Runtime-only snapshot from the last completed physics tick. Velocities
// are relative to the support body, in world coordinates and SI units.
struct MovementBlackboard {
    MovementPhase phase = MovementPhase::Grounded;
    std::array<float, 3> velocity{};
    std::array<float, 3> acceleration{};
    std::array<float, 3> groundNormal{0, 1, 0};
    float directionDegrees = 0;
    bool grounded = false;
};
}
