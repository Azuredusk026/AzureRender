#pragma once

#include "render/RenderSettings.hpp"

#include <nlohmann/json.hpp>
#include <stdexcept>
#include <type_traits>

namespace azurerender {

// A single typed list for levels, scene documents and sparse workbench drafts.
// Exposure and LUT asset resolution belong to the existing environment/content paths.
template<class Visit> void visitPostControls(Visit visit) {
    visit("bloomEnabled", &BloomSettings::enabled, 0., 1.);
    visit("bloomThreshold", &BloomSettings::threshold, 0., 8.);
    visit("bloomStrength", &BloomSettings::strength, 0., 2.);
    visit("bloomSoftKnee", &BloomSettings::softKnee, 0., 1.);
    visit("bloomScatter", &BloomSettings::scatter, 0., 1.);
    visit("toneMapping", &GradeSettings::toneMappingEnabled, 0., 1.);
    visit("toneCurve", &GradeSettings::toneCurve, 0., 1.);
    visit("whiteBalance", &GradeSettings::whiteBalance, -100., 100.);
    visit("lutContribution", &GradeSettings::lutContribution, 0., 1.);
    visit("saturation", &GradeSettings::saturation, 0., 2.);
    visit("vibrance", &GradeSettings::vibrance, -2., 3.);
    visit("contrast", &GradeSettings::contrast, 0., 2.);
    visit("tint", &GradeSettings::tint, 0., 2.);
    visit("gradeLift", &GradeSettings::lift, -1., 1.);
    visit("gradeGamma", &GradeSettings::gamma, .2, 4.);
    visit("vignetteStrength", &GradeSettings::vignetteStrength, 0., 1.);
    visit("vignetteInner", &GradeSettings::vignetteInner, 0., 2.);
    visit("vignetteOuter", &GradeSettings::vignetteOuter, .05, 3.);
    visit("lensDispersion", &GradeSettings::lensDispersion, -.05, .05);
    visit("lensRain", &ScreenLensSettings::rain, 0., 1.);
    visit("lensRipple", &ScreenLensSettings::ripple, 0., 1.);
    visit("lensRadius", &ScreenLensSettings::radius, 0., 12.);
    visit("lensFocus", &ScreenLensSettings::focus, .01, 100000.);
    visit("lensRange", &ScreenLensSettings::range, .01, 100000.);
    visit("lensWeatherFirst", &ScreenLensSettings::weatherFirst, 0., 1.);
}

template<class Settings, class Owner, class T>
auto& postControl(Settings& settings, T Owner::*field) {
    if constexpr (std::is_same_v<Owner, BloomSettings>) return settings.bloom.*field;
    else if constexpr (std::is_same_v<Owner, ScreenLensSettings>) return settings.lens.*field;
    else return settings.grade.*field;
}

inline bool isPostControl(std::string_view key) {
    bool known = false;
    visitPostControls([&](const char* name, auto, double, double) { known |= key == name; });
    return known;
}

inline nlohmann::json encodePostControls(const RenderSettings& settings, bool changedOnly) {
    static const RenderSettings defaults;
    auto values = nlohmann::json::object();
    visitPostControls([&](const char* key, auto field, double, double) {
        const auto& value = postControl(settings, field);
        if (changedOnly && value == postControl(defaults, field)) return;
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, ToneCurve>) {
            values[key] = value == ToneCurve::Neutral ? "neutral" : "aces";
        } else if constexpr (std::is_same_v<T, std::optional<float>>) {
            if (value) values[key] = *value;
        } else values[key] = value;
    });
    return values;
}

inline void decodePostControls(RenderSettings& settings, const nlohmann::json& data) {
    visitPostControls([&](const char* key, auto field, double, double) {
        const auto it = data.find(key);
        if (it == data.end()) return;
        auto& value = postControl(settings, field);
        using T = std::decay_t<decltype(value)>;
        const auto invalid = [&] { throw std::invalid_argument(std::string("Invalid post-process field: ") + key); };
        if constexpr (std::is_same_v<T, ToneCurve>) {
            if (*it == "neutral") value = ToneCurve::Neutral;
            else if (*it == "aces") value = ToneCurve::Aces;
            else invalid();
        } else if constexpr (std::is_same_v<T, bool>) {
            if (!it->is_boolean()) invalid();
            value = it->get<bool>();
        } else if constexpr (std::is_same_v<T, float> || std::is_same_v<T, std::optional<float>>) {
            if (!it->is_number()) invalid();
            value = it->get<float>();
        } else {
            if (!it->is_array() || it->size() != value.size()) invalid();
            for (std::size_t i = 0; i < value.size(); ++i) {
                if (!it->at(i).is_number()) invalid();
                value[i] = it->at(i).get<float>();
            }
        }
    });
}
} // namespace azurerender
