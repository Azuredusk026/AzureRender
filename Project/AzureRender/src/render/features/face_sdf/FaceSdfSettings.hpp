#pragma once
#include "render/features/FeatureValue.hpp"

namespace azurerender {
struct FaceSdfSettings {
    static constexpr const char* kVolumeId = "azure.volume.face-sdf";
    static constexpr std::uint32_t kSchemaVersion = 1;

    bool enabled = true;
    bool mirrorHorizontal = false;
    float threshold = 0.50F;
    float softness = 0.08F;
    float noseShadowStrength = 0.0F;
    float jawShadowStrength = 0.0F;
    std::array<float, 4> shadowColor{0.55F, 0.36F, 0.34F, 0.55F};

    void validate() const {
        using feature::requireRange;
        requireRange(threshold, 0.0F, 1.0F, "faceSdf.threshold");
        requireRange(softness, 0.001F, 0.5F, "faceSdf.softness");
        requireRange(noseShadowStrength, 0.0F, 1.0F, "faceSdf.noseShadowStrength");
        requireRange(jawShadowStrength, 0.0F, 1.0F, "faceSdf.jawShadowStrength");
        for (const float channel : shadowColor) {
            requireRange(channel, 0.0F, 1.0F, "faceSdf.shadowColor channel");
        }
    }
    void blendFrom(const FaceSdfSettings& source, float weight) {
        source.validate();
        feature::blend(enabled, source.enabled, weight);
        feature::blend(mirrorHorizontal, source.mirrorHorizontal, weight);
        feature::blend(threshold, source.threshold, weight);
        feature::blend(softness, source.softness, weight);
        feature::blend(noseShadowStrength, source.noseShadowStrength, weight);
        feature::blend(jawShadowStrength, source.jawShadowStrength, weight);
        feature::blend(shadowColor, source.shadowColor, weight);
    }
};
} // namespace azurerender
