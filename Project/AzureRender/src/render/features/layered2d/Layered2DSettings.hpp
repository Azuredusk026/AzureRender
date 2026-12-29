#pragma once
#include "render/features/FeatureValue.hpp"

namespace azurerender {
struct Layered2DSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;
    static constexpr const char* kVolumeId = "azure.volume.layered-2d";
    unsigned view = 0;
    float light = 1.F, weather = 1.F, blur = 1.F;

    void validate() const {
        using feature::requireRange;
        if (view > 6) throw std::invalid_argument("Unknown 2D layer view");
        requireRange(light, 0.F, 2.F, "layeredLight");
        requireRange(weather, 0.F, 2.F, "layeredWeather");
        requireRange(blur, 0.F, 2.F, "layeredBlur");
    }
    void blendFrom(const Layered2DSettings& source, float weight) {
        source.validate();
        feature::blend(light, source.light, weight);
        feature::blend(weather, source.weather, weight);
        feature::blend(blur, source.blur, weight);
        if (weight >= .5F) view = source.view;
    }
};
} // namespace azurerender
