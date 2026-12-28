#pragma once

#include <array>
#include <string>

namespace azurerender {

// A texture-only overlay. It never requests a second scene view or samples
// the destination, so it can stay active while the rest of the UI runs.
struct ScreenSignal {
    static constexpr const char* kTypeId = "azure.screen-signal";
    float ratio = 0.F;
    float unstable = 0.F;
    float length = .5F;
    float dotScale = 32.F;
    float speed = 12.F;
    std::array<float, 3> color{.5F, .5F, .5F};
    std::array<float, 3> color2{1.F, 1.F, 1.F};
    std::string ramp;
    std::string ramp2;
    std::string flow;
    std::string timeline;

    std::array<float, 12> parameters(float time) const noexcept {
        return {time, ratio, unstable, length, dotScale, speed,
                color[0], color[1], color[2], color2[0], color2[1], color2[2]};
    }
};
} // namespace azurerender
