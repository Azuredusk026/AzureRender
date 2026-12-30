#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace azurerender {

// CPU counterpart of shaders/sky.glsl for a normalized, world-space direction.
inline std::array<float, 3> proceduralSkyRadiance(float x, float y, float z) {
    using Color = std::array<float, 3>;
    const auto smooth = [](float a, float b, float t) {
        const float s = std::clamp((t-a)/(b-a), 0.F, 1.F);
        return s*s*(3.F-2.F*s);
    };
    constexpr Color horizon{.54F,.66F,.78F}, zenith{.055F,.17F,.38F}, ground{.12F,.14F,.17F};
    constexpr Color haze{1.F,.66F,.3F}, sun{8.F,6.4F,4.5F};
    const float alignment = std::max((.48F*x+.72F*y+.5F*z)/std::sqrt(.48F*.48F+.72F*.72F+.25F),0.F);
    const float skyAmount = std::pow(std::max(y,0.F),.45F);
    const float groundAmount = std::exp(std::min(y,0.F)*18.F);
    const float glow = std::pow(alignment,24.F)*.35F;
    const float disc = smooth(.9995F,.99985F,alignment);
    const float transition = smooth(-.025F,.025F,y);
    Color value{};
    for (unsigned i=0; i<3; ++i) {
        const float h = horizon[i]*(.88F+.12F*x);
        const float sky = h+(zenith[i]-h)*skyAmount+haze[i]*glow+sun[i]*disc;
        const float below = ground[i]+(h-ground[i])*groundAmount;
        value[i] = below+(sky-below)*transition;
    }
    return value;
}

} // namespace azurerender
