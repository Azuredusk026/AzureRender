#pragma once

#include <array>
#include <cstdint>

namespace azurerender {

struct GroundGridUniform {
    std::array<float, 16> viewProjection{};
    std::array<float, 4> minor{}, major{}, xAxis{}, zAxis{}, options{};
};
static_assert(sizeof(GroundGridUniform) == 144);

struct HudVertex {
    std::array<float, 2> position;
    std::array<std::uint8_t, 4> color;
};
static_assert(sizeof(HudVertex) == 12);

} // namespace azurerender
