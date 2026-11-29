#pragma once

#include <array>
#include <cstdint>

namespace azurerender {

struct AtmosphereComponent {
    static constexpr const char* kTypeId = "azure.atmosphere";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = false;
    float planetRadiusMeters = 6360000.F;
    float atmosphereHeightMeters = 100000.F;
    float rayleighScaleHeightMeters = 8000.F;
    float mieScaleHeightMeters = 1200.F;
    std::array<float, 3> rayleighScatteringPerMeter{5.802e-6F, 13.558e-6F, 33.1e-6F};
    float mieScatteringPerMeter = 3.996e-6F;
    float mieAbsorptionPerMeter = .444e-6F;
    float mieAnisotropy = .8F;
    std::array<float, 3> ozoneAbsorptionPerMeter{.65e-6F, 1.881e-6F, .085e-6F};
    float ozoneCenterMeters = 25000.F;
    float ozoneHalfWidthMeters = 15000.F;
    // World-space unit direction from the observer toward the sun, with +Y up.
    std::array<float, 3> sunDirection{0.F, 1.F, 0.F};
    // Linear RGB irradiance in W/m² and dimensionless linear RGB reflectance.
    std::array<float, 3> solarIrradiance{1.F, 1.F, 1.F};
    std::array<float, 3> groundAlbedo{.25F, .25F, .25F};
};

struct OceanSurfaceComponent {
    static constexpr const char* kTypeId = "azure.ocean-surface";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = true;
    float waterLevelMeters = 0.F;
    float windSpeedMetersPerSecond = 12.F;
    float windDirectionDegrees = 0.F;
    float waveHeightMeters = 1.F;
    float patchLengthMeters = 128.F;
    std::uint32_t cascadeCount = 3;
    std::uint32_t seed = 1;
};

struct VolumetricCloudComponent {
    static constexpr const char* kTypeId = "azure.volumetric-cloud";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = true;
    bool earthCurvature = true;
    float planetRadiusMeters = 6378000.F;
    float densityMultiplier = .588F;
    float altitudeDistortion = .25F;
    float powderEffectIntensity = .25F;
    float multiScattering = .5F;
    std::array<float,3> scatteringTint = {.74F,.93F,1.F};
    float shadowSpanMeters = 8000.F;
    std::uint32_t lightSteps = 6;
    float baseAltitudeMeters = 1200.F;
    float layerThicknessMeters = 7000.F;
    float coverage = .45F;
    float extinctionPerMeter = .001F;
    float windSpeedMetersPerSecond = 10.F;
    float windDirectionDegrees = 0.F;
    float historyWeight = .9F;
    std::uint32_t maxSteps = 64;
};

}  // namespace azurerender
