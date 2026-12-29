#pragma once
#include "render/features/FeatureValue.hpp"

namespace azurerender {
struct ScreenLensSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;
    static constexpr const char* kVolumeId = "azure.volume.lens";
    float rain = 0, ripple = 0, radius = 0, focus = 5, range = 2;
    bool weatherFirst = false;

    [[nodiscard]] bool active() const noexcept { return rain > 0 || ripple > 0 || radius > 0; }

    template <class Visit> static void controls(Visit visit) {
        visit(feature::Control{"lensRain", "rain", "雨滴"}, &ScreenLensSettings::rain, 0., 1.);
        visit(feature::Control{"lensRipple", "ripple", "涟漪"}, &ScreenLensSettings::ripple, 0., 1.);
        visit(feature::Control{"lensRadius", "radius", "模糊半径"}, &ScreenLensSettings::radius, 0., 12.);
        visit(feature::Control{"lensFocus", "focus", "焦距"}, &ScreenLensSettings::focus, .01, 100000.);
        visit(feature::Control{"lensRange", "range", "清晰范围"}, &ScreenLensSettings::range, .01, 100000.);
        visit(feature::Control{"lensWeatherFirst", "weatherFirst", "先处理天气"}, &ScreenLensSettings::weatherFirst,
              0., 1.);
    }
    void validate() const { feature::validateControls(*this); }
    void blendFrom(const ScreenLensSettings& source, float weight) {
        try {
            source.validate();
        } catch (const std::invalid_argument& reason) {
            throw std::invalid_argument(std::string("Invalid lens volume settings: ") + reason.what());
        }
        feature::blendControls(*this, source, weight);
    }
};
} // namespace azurerender
