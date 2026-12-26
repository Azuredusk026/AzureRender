#pragma once

#include <array>
#include <cstdint>

namespace azurerender {

// Coefficients are in inverse metres. An unbounded medium can be used
// independently, e.g. for a theatrical light in a participating air volume.
struct WaterMediumComponent {
    static constexpr const char* kTypeId = "azure.water-medium";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = true;
    bool boundedByOcean = true;
    std::array<float, 3> absorptionPerMeter{.242F, .060F, .016F};
    std::array<float, 3> scatteringPerMeter{.038F, .040F, .039F};
    std::array<float, 3> ambientRadiance{.11F, .36F, .45F};
    float refractiveIndex = 1.333F;
    float windowSlopeScale = 1.F;
    float maxDistanceMeters = 120.F;
    float heightFalloff = 0.F;
    float referenceHeightMeters = 0.F;
    std::array<float, 3> volumeCenter{};
    std::array<float, 3> volumeRadii{1.F, 1.F, 1.F};
    float volumeDensity = 0.F;
    float sunScatter = 1.F;
    float spotScatter = 1.F;
    float sunAnisotropy = .6F;
    float spotAnisotropy = .3F;
    std::uint32_t lightSteps = 16;
    bool fullResolution = false;
    bool volumeShadows = true;
    float causticStrength = 0.F;
    float causticDepthMeters = 10.F;
    float snowDensity = 0.F;
    float snowBrightness = 1.F;
    std::array<float, 3> driftMetersPerSecond{.075F, -.035F, .025F};
    float wideGlow = 0.F;
    float defocusPixels = 0.F;
    float focusDistanceMeters = 5.F;
    float vignette = 0.F;
    std::uint32_t diagnostic = 0;
};

} // namespace azurerender
