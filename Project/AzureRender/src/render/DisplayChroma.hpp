#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace azurerender {

// The minimum Vulkan push budget leaves two bytes for chromatic adaptation.
// Keep signed temperature/tint bit-identical when vibrance is disabled. Bytes
// 101..155 are outside the temperature domain. Their layout is shared with
// display_transform.glsl. A neutral white point gets 0.01 vibrance precision.
inline std::uint32_t packDisplayChroma(std::array<float, 2> white, float vibrance) {
    const auto axis = [](float v) { return std::lround(std::clamp(v, -100.F, 100.F)); };
    const auto x = axis(white[0]), y = axis(white[1]);
    const auto v = std::clamp(vibrance, -2.F, 3.F);
    if (std::abs(v) < .005F) return (x & 255U) | ((y & 255U) << 8U);
    if (x == 0 && y == 0) {
        const auto steps = static_cast<unsigned>(200 + std::lround(v * 100.F));
        return (152U + (steps >> 8U)) | ((steps & 255U) << 8U);
    }
    // Joint mode uses 51 vibrance steps and a signed square-law scale for
    // each axis so small adjustments around D65 retain finer resolution.
    const auto component = [](float c) {
        const float t = std::sqrt(std::abs(std::clamp(c, -100.F, 100.F)) * .01F);
        return static_cast<unsigned>(7 + std::lround(std::copysign(7.F * t, c)));
    };
    return static_cast<unsigned>(121 + std::lround(v * 10.F)) |
           (component(white[0]) << 8U) | (component(white[1]) << 12U);
}

} // namespace azurerender
