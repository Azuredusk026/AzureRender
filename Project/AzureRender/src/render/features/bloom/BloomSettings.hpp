#pragma once
#include "render/features/FeatureValue.hpp"
#include <optional>

namespace azurerender {
struct BloomSettings {
    static constexpr const char* kVolumeId = "azure.volume.bloom";
    static constexpr std::uint32_t kSchemaVersion = 1;

    bool enabled = true;
    float threshold = 1.05F;
    float strength = 0.16F;
    float softKnee = 0.0F;
    // An absent override inherits the render host's pyramid spread.
    std::optional<float> scatter;

    template <class Visit> static void controls(Visit visit) {
        visit(feature::Control{"bloomEnabled", "enabled", "开启"}, &BloomSettings::enabled, 0., 1.);
        visit(feature::Control{"bloomThreshold", "threshold", "阈值"}, &BloomSettings::threshold, 0., 8.);
        visit(feature::Control{"bloomStrength", "strength", "强度"}, &BloomSettings::strength, 0., 2.);
        visit(feature::Control{"bloomSoftKnee", "softKnee", "阈值过渡"}, &BloomSettings::softKnee, 0., 1.);
        visit(feature::Control{"bloomScatter", "scatter", "扩散比例（-1 继承）"}, &BloomSettings::scatter, 0., 1.);
    }
    void validate() const { feature::validateControls(*this); }
    void blendFrom(const BloomSettings& source, float weight) {
        source.validate();
        feature::blend(threshold, source.threshold, weight);
        feature::blend(softKnee, source.softKnee, weight);

        // Preserve authored strength at the disabled endpoint. Interpolate
        // emitted energy when the enable state changes within a blend.
        if (weight == 1 || enabled == source.enabled) {
            enabled = source.enabled;
            feature::blend(strength, source.strength, weight);
        } else {
            if (!enabled) strength = 0;
            feature::blend(strength, source.enabled ? source.strength : 0.F, weight);
            enabled = strength > 0;
        }
        if (source.scatter) {
            if (!scatter)
                scatter = source.scatter;
            else
                feature::blend(*scatter, *source.scatter, weight);
        }
    }
};
} // namespace azurerender
