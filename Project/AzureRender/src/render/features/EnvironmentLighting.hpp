#pragma once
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
struct CloudShadowBinding : FeatureImageBinding { float spanMeters,heightMeters; };
inline constexpr RenderGraphKey<CloudShadowBinding> cloudGroundShadow{"environment.cloud-shadow"};
}
