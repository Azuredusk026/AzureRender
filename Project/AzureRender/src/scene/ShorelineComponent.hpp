#pragma once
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
};
} // namespace azurerender
