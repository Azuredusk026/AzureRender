#pragma once

#include <cstdint>

namespace azurerender::scene {

// Low-cost, world-locked background for a procedural sky. This component
// owns no history or images. The scene's sky colour and EV remain authoritative.
struct SkyLayer {
    static constexpr const char* kTypeId = "azure.sky-layer";
    static constexpr std::uint32_t kVersion = 1;
    bool enabled = true;
    float cloudCoverage = .48F;
    float starIntensity = 0.F;
    float horizon = 0.F; // sine of the apparent horizon elevation
};

} // namespace azurerender::scene
