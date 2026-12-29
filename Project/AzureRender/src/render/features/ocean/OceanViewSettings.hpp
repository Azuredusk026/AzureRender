#pragma once
#include "render/features/FeatureValue.hpp"
#include "scene/EnvironmentComponents.hpp"
#include <algorithm>

namespace azurerender {
// These controls act on the selected surface for this camera. Resource
// resolution, spectrum seed and simulation time belong to the ocean.
struct OceanViewSettings {
    static constexpr const char* kVolumeId = "azure.volume.ocean";
    float foamScale = 1, roughnessBias = 0, reflectionScale = 1;

    void validate() const {
        feature::requireRange(foamScale, 0, 4, "ocean.foamScale");
        feature::requireRange(roughnessBias, -1, 1, "ocean.roughnessBias");
        feature::requireRange(reflectionScale, 0, 1, "ocean.reflectionScale");
    }
    void blendFrom(const OceanViewSettings& source, float weight) {
        source.validate();
        feature::blend(foamScale, source.foamScale, weight);
        feature::blend(roughnessBias, source.roughnessBias, weight);
        feature::blend(reflectionScale, source.reflectionScale, weight);
    }
    void apply(OceanSurfaceComponent& value) const {
        validate();
        value.foamCoverage = std::clamp(value.foamCoverage * foamScale, 0.F, 4.F);
        value.surfaceRoughness = std::clamp(value.surfaceRoughness + roughnessBias, .025F, 1.F);
        value.skyReflectionStrength *= reflectionScale;
    }
};
} // namespace azurerender
