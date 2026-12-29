#pragma once

#include <array>
#include <filesystem>
#include <optional>

namespace azurerender {

// Render-thread values with resolved paths. No world, database or component
// references cross the frame snapshot boundary.
struct ScreenEffectInputs {
    struct Blackout {
        std::filesystem::path ramp, timeline;
        float ratio;
        bool blind;
        float unstable, length, dotScale, speed, blindTop, blindBottom;
    };
    struct Chromatic {
        std::filesystem::path noise, timeline;
        float ratio, unstable, filamentScale, rage;
    };
    struct Move {
        std::filesystem::path bands, instability, flow, timeline;
        float ratio, speed, unstable;
    };
    struct Glitch {
        std::filesystem::path timeline;
        float ratio, length, dotScale, speed, unstable;
        bool cameraActive;
        float fieldOfView, nearPlane, farPlane;
    };
    struct Signal {
        std::filesystem::path ramp, ramp2, flow, timeline;
        std::array<float, 12> values;
    };
    std::optional<Blackout> blackout;
    std::optional<Chromatic> chromatic;
    std::optional<Move> move;
    std::optional<Glitch> glitch;
    std::optional<Signal> signal;
    float noiseOpacity = 0;
    bool frameHold = false;
};
} // namespace azurerender
