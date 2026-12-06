#pragma once

#include <array>
#include <cstdint>

namespace azurerender {

struct AtmosphereComponent {
    static constexpr const char* kTypeId = "azure.atmosphere";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = false;
    bool driveDirectionalLight = false;
    float rayleighMaximumAltitudeMeters = 55262.F;
    float mieMaximumAltitudeMeters = 8289.F;
    float fogBaseMeters = 26.F;
    float fogTopMeters = 104.F;
    float fogMeanFreePathMeters = 500.F;
    float fogAnisotropy = .65F;
    std::array<float,3> fogTint = {.85F,.96F,1.F};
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
    float sunDiskRadiusDegrees = .31225355F;
    // Linear RGB irradiance in W/m² and dimensionless linear RGB reflectance.
    std::array<float, 3> solarIrradiance{1.F, 1.F, 1.F};
    std::array<float, 3> groundAlbedo{.25F, .25F, .25F};
};

struct OceanSurfaceComponent {
    static constexpr const char* kTypeId = "azure.ocean-surface";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = true;
    std::uint32_t swellCount = 5;
    float swellLongestMeters = 180.F;
    float swellShortestMeters = 40.F;
    float swellStrength = 1.F;
    float swellSteepness = .65F;
    float waterDepthMeters = 35.F;
    float fetchMeters = 45000.F;
    float peakEnhancement = 3.3F;
    float secondarySwellWeight = .22F;
    float secondaryDirectionDegrees = 32.F;
    float shortWaveFadeMeters = .020F;
    float choppiness = 1.4F;
    float foamPersistence = .5F;
    float foamCoverage = 1.F;
    float foamThreshold = .72F;
    float foamLaceScale = 1.F;
    float contactFoamStrength = 1.F;
    float absorptionDistance = 3.6F;
    float surfaceRoughness = .14F;
    float skyReflectionStrength = 1.F;
    std::array<float,3> refractionColor = {.20F,.95F,1.F};
    std::array<float,3> scatteringColor = {.0025F,.016F,.034F};
    float heightScattering = .35F;
    float displacementScattering = .65F;
    float directLightTipScattering = 1.F;
    float directLightBodyScattering = .86F;
    float waterLevelMeters = 0.F;
    float windSpeedMetersPerSecond = 12.F;
    float windDirectionDegrees = 0.F;
    float waveHeightMeters = 1.F;
    float patchLengthMeters = 4.7F;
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
    float shapeScale = 1.F;
    float extinctionPerMeter = .001F;
    float windSpeedMetersPerSecond = 10.F;
    float windDirectionDegrees = 0.F;
    float historyWeight = .9F;
    std::uint32_t maxSteps = 64;
};

}  // namespace azurerender
