#pragma once
#include <array>
#include <cstdint>

namespace azurerender {
// Optional companion to azure.ocean-surface on the same scene node.
struct ShorelineComponent {
    static constexpr const char* kTypeId = "azure.shoreline";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = true;
    float depthMeters = 1.4F;
    float foamStrength = 1.F;
    float bottomVisibility = .76F;
    float swashPeriodSeconds = 4.F;
    // A zero grade selects optical-only shallows over arbitrary opaque meshes.
    float beachGrade = 0.F;
    float landwardDegrees = 90.F;
    float shorelineOffsetMeters = 0.F;
    float runupMeters = 2.F;
    // Amplitude in metres, wavelength in metres and phase in radians.
    std::array<float,3> primaryBend{0.F,20.F,0.F};
    std::array<float,3> secondaryBend{0.F,8.F,0.F};
};

// Attach to a static mesh instance. Its opaque upper surface displaces
// shallow water independently of the active camera and the depth buffer.
struct ShoreObstacleComponent {
    static constexpr const char* kTypeId = "azure.shore-obstacle";
    static constexpr std::uint32_t kVersion = 1;
    bool enabled = true;
};
} // namespace azurerender
