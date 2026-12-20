#pragma once

#include "render/TemporalViewState.hpp"
#include <string_view>

namespace azurerender {

// A reset view is rasterized without jitter. A history rejection at a later
// point still needs its current sample returned to the output pixel center.
enum class TemporalCurrentKernel { Disabled, Linear, Quadratic };

constexpr TemporalCurrentKernel temporalCurrentKernel(const char* optIn) noexcept {
    const std::string_view mode = optIn ? optIn : "";
    if (mode == "1") return TemporalCurrentKernel::Linear;
    if (mode == "quadratic") return TemporalCurrentKernel::Quadratic;
    return TemporalCurrentKernel::Disabled;
}

inline std::array<float,4> temporalCurrentFilter(const TemporalPreparedFrame& frame, TemporalCurrentKernel kernel) {
    if (kernel == TemporalCurrentKernel::Disabled || !frame.previous) return {};
    const auto offset = temporalJitterPixels(frame.sampleIndex);
    return {offset[0], offset[1], 1.F, kernel == TemporalCurrentKernel::Quadratic ? 1.F : 0.F};
}

} // namespace azurerender
