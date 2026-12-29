#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace azurerender::scene {

// World-space, Y-up bed. The resource selects a square XZ grid in metres.
// An empty source selects the flat plane, useful for calibration and snow.
struct GranularSurface {
    static constexpr const char* kTypeId = "azure.granular-surface";
    static constexpr std::uint32_t kVersion = 1;
    bool enabled = true;
    std::string heightResource;
    std::string actor;
    float recoverySeconds = 7.5F;
    float smoothing = .0022F;
    float depth = .043F;
    float rippleScale = 1.F;
    float rippleStrength = 1.F;
    float sparkle = 1.F;
    float spray = 1.F;
    float driftDensity = 0.F;
    float windSpeedMetersPerSecond = 3.5F;
    float windDirectionDegrees = -23.F;
    float hazeDistance = 82.F;
    std::array<float, 3> lightColor{1.42F, .38F, .21F};
    std::array<float, 3> shadeColor{.287F, .132F, .115F};
    std::array<float, 3> hazeColor{1.36F, .45F, .277F};
};
} // namespace azurerender::scene
