#pragma once

#include "runtime/physics/MovementBlackboard.hpp"
#include <cstdint>

namespace azurerender {
// Value snapshot: readers can compare event counts even when a render
// interval spans multiple completed simulation ticks.
struct MovementSample {
    game::MovementBlackboard last;
    std::array<float,3> support{};
    float impactSpeed=0;
    std::uint64_t tick=0, takeoffs=0, landings=0;
};
}
