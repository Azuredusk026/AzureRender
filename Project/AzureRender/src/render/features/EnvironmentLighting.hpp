#pragma once
#include <algorithm>
#include <array>
#include "extensions/IExecutableRenderFeature.hpp"
#include "render/features/FeatureViewMatrices.hpp"
#include "render/features/FeatureGpuResources.hpp"

namespace azurerender {
struct EnvironmentSun {
    std::array<float,3> direction{.4F,.8F,.4472F};
    std::array<float,3> irradiance{1,1,1};
};
inline constexpr RenderGraphKey<EnvironmentSun> environmentSun{"environment.sun"};
struct CloudNoiseVolumes { FeatureImageBinding shape, detail, weather; };
inline constexpr RenderGraphKey<CloudNoiseVolumes> cloudNoiseVolumes{"environment.cloud-noise"};
struct CloudReflection {
    FeatureImageBinding radiance;
    internal::Matrix4 currentWorldToPriorClip;
    bool usedAtmosphere{};
};
inline constexpr RenderGraphKey<CloudReflection> cloudReflection{"environment.cloud-reflection"};
inline constexpr RenderGraphKey<bool> requestCloudBackground{"environment.request-cloud-background"};
struct CloudShadowBinding : FeatureImageBinding {
    float spanMeters,heightMeters;
    internal::Vector3 sunDirection;

    std::array<float,2> groundToCloudOffsetXZ() const noexcept {
        // Apply the normalized vertical floor to the same ray used to generate the shadow.
        const float vertical=std::max(sunDirection[1],.12F*internal::vectorLength(sunDirection));
        if(vertical<=0.F) return {};
        return {sunDirection[0]/vertical*heightMeters,sunDirection[2]/vertical*heightMeters};
    }
};
inline constexpr RenderGraphKey<CloudShadowBinding> cloudGroundShadow{"environment.cloud-shadow"};

struct AtmosphereLighting {
    FeatureImageBinding transmittance, multipleScattering, skyView, aerialPerspective;
    std::array<float, 3> sunDirection, solarIrradiance;
    std::array<float,4> fog;
    std::array<float,3> fogTint;
    std::array<float,2> planetRadiusAndHeight;
    bool opticalTablesChanged{};
};
inline bool canReuseAtmosphereLighting(bool previouslyEnabled,const AtmosphereLighting* current) noexcept {
    return previouslyEnabled==(current!=nullptr) && (!current || !current->opticalTablesChanged);
}
inline constexpr RenderGraphKey<AtmosphereLighting> atmosphereLighting{"environment.atmosphere"};
}
