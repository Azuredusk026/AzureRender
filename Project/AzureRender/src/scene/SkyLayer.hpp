#pragma once

#include <array>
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
    // Optional strata and grouped stars. Neutral defaults reproduce the v1 sky.
    float cloudDepth = 0.F;
    float cloudSoftness = 1.F;
    float starClustering = 0.F;
    float starDensity = 1.F;
    float gradientMix = 0.F;
    std::array<float, 3> zenithColor{.06F,.18F,.52F};
    std::array<float, 3> horizonColor{.66F,.78F,1.F};
    float aurora = 0.F;
    float cityLights = 0.F;
    // 0 off, 1 rain, 2 snow, 3 petals, 4 motes, 5 bubbles, 6 fireworks.
    int particleKind = 0;
    float particleDensity = .5F;
    float particleSize = 1.F;
    float particleSpeed = 1.F;
    float wind = 0.F;
    std::array<float, 3> particleTint{1.F,1.F,1.F};
    int seed = 0;
    // Scale only the visible backdrop, independently of sky-fed surface light.
    float backgroundScale = 1.F;
    // Authored linear radiance. The light direction points from the emitter
    // into the scene, consistent with a directional light's shape.
    float cloudLighting = 0.F;
    std::array<float, 3> cloudColor{.6F, .65F, .7F};
    std::array<float, 3> cloudHighlightColor{1.F, 1.F, 1.F};
    std::array<float, 3> highAltitudeCloudColor{1.F, 1.F, 1.F};
    std::array<float, 3> hazeColor{.6F, .7F, .85F};
    std::array<float, 3> cloudLightDirection{0.F, -1.F, 0.F};
    float cloudSunHighlightFalloff = 16.F;
    // A distant horizon bank has its own silhouette and optical coverage.
    float cloudBankHeight = 0.F;
    float cloudBankVariation = 0.F;
    float cloudBankOpacity = 1.F;
};

} // namespace azurerender::scene
