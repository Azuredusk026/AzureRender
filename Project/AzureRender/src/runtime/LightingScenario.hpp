#pragma once

#include "diagnostics/RuntimeDiagnostics.hpp"
#include "runtime/PostProcessControls.hpp"
#include "scene/SkyLayer.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>

namespace azurerender::lighting {
using Json = nlohmann::json;
using Rgb = std::array<float, 3>;
inline constexpr char kRoot[] = "@azure/lighting-scenario";
inline constexpr char kFill[] = "@azure/character-fill";

inline float number(const Json& value, double lo, double hi) {
    if (!value.is_number() || !std::isfinite(value.get<double>()) || value < lo || value > hi)
        throw std::invalid_argument("Invalid lightingScenario number");
    return value.get<float>();
}

inline Rgb triple(const Json& value, float lo, float hi) {
    if (!value.is_array() || value.size() != 3)
        throw std::invalid_argument("Expected three lightingScenario components");
    return {number(value[0], lo, hi), number(value[1], lo, hi), number(value[2], lo, hi)};
}

// A three-band Planck approximation relative to a neutral 6500 K emitter.
// Authored linear RGB has priority, so pre-tinted lamps are never tinted twice.
inline Rgb emitterColour(const Json& light) {
    const auto kelvin = number(light.value("colorTemperature", Json(6500)), 1000, 40000);
    if (light.contains("color")) return triple(light.at("color"), 0, 64);
    Rgb rgb{610, 550, 460};
    for (auto& wavelength : rgb) {
        const double c = 1.4387769e7 / wavelength;
        wavelength = static_cast<float>(std::expm1(c / 6500.) / std::expm1(c / kelvin));
    }
    const auto peak = *std::max_element(rgb.begin(), rgb.end());
    for (auto& value : rgb) value /= peak;
    return rgb;
}

inline void applySky(Json& document, Json& components, const Json& sky, const std::string& preset) {
    if (!sky.is_object()) throw std::invalid_argument("Expected lightingScenario.sky");
    auto& settings = document["renderSettings"];
    settings["skyMode"] = static_cast<unsigned>(SkyMode::Procedural);
    if (sky.contains("color")) settings["skyColor"] = triple(sky.at("color"), 0, 1);
    if (sky.contains("intensity")) settings["skyIntensity"] = number(sky.at("intensity"), 0, 32);
    if (sky.contains("material")) {
        const auto& overlay = sky.at("material");
        if (!settings.contains("skyMaterial") || !overlay.is_object())
            throw std::invalid_argument("lightingScenario.sky.material requires renderSettings.skyMaterial");
        for (const auto& [group, block] : overlay.items()) {
            if ((group != "sky" && group != "clouds" && group != "fog") || !block.is_object())
                throw std::invalid_argument("Invalid sky material override: " + group);
            settings.at("skyMaterial")[group].update(block);
        }
    }
    const auto coverage = preset == "cloudy" ? .88F : preset == "night" ? .23F : .48F;
    using Layer = scene::SkyLayer;
    components[Layer::kTypeId] = {{"type", Layer::kTypeId}, {"version", Layer::kVersion},
        {"data", {{"enabled", true},
                  {"cloudCoverage", number(sky.value("cloudCoverage", Json(coverage)), 0, 1)},
                  {"starIntensity", number(sky.value("starIntensity", Json(preset == "night" ? 1.F : 0.F)), 0, 8)},
                  {"horizon", number(sky.value("horizon", Json(0.F)), -.75F, .75F)}}}};
    // The reflected sky component validates the remaining optional fields.
    // Keep scene exposure and renderer replacement outside the component.
    auto& data = components[Layer::kTypeId]["data"];
    for (const auto& [key, value] : sky.items()) {
        if (key == "color" || key == "intensity" || key == "replaceNodes" || key == "material" || data.contains(key)) continue;
        data[key] = value;
    }
    if (!sky.contains("replaceNodes")) return;
    const auto& ids = sky.at("replaceNodes");
    if (!ids.is_array()) throw std::invalid_argument("Expected a list of replaced sky renderers");
    std::set<std::string> remaining;
    for (const auto& id : ids)
        if (!id.is_string() || id.get_ref<const std::string&>().empty() || !remaining.insert(id.get<std::string>()).second)
            throw std::invalid_argument("Invalid or duplicate sky renderer id");
    for (auto& node : document.at("nodes")) {
        if (!remaining.erase(node.at("id").get<std::string>())) continue;
        if (!node.contains("resourceId") || !node.at("components").contains("azure.renderable"))
            throw std::invalid_argument("Sky replacement requires a renderable node");
        node.at("components").at("azure.renderable").at("data")["visible"] = false;
    }
    if (!remaining.empty()) throw std::invalid_argument("Unknown sky renderer: " + *remaining.begin());
}

inline void applyInteriorLights(Json& document, const Json& controls) {
    if (!controls.is_array()) throw std::invalid_argument("Expected lightingScenario.interiorLights array");
    std::set<std::string> ids;
    for (const auto& control : controls) {
        const auto id = control.at("id").get<std::string>();
        if (id.empty() || !ids.insert(id).second) throw std::invalid_argument("Invalid or duplicate interior light id");
        auto& lights = document.at("lights");
        const auto lamp = std::find_if(lights.begin(), lights.end(),
            [&](const auto& light) { return light.at("id") == id; });
        const bool enabled = control.value("enabled", true);
        if (control.contains("intensity")) number(control.at("intensity"), 0, 64);
        if (control.contains("radius")) number(control.at("radius"), .001, 65536);
        if (control.contains("falloffExponent")) number(control.at("falloffExponent"), .001, 64);
        if (control.contains("specularScale")) number(control.at("specularScale"), 0, 64);
        const bool tint = control.contains("color") || control.contains("colorTemperature");
        const auto color = tint ? emitterColour(control) : Rgb{};
        if (lamp == lights.end()) {
            RuntimeDiagnostics::instance().warning("lighting", "Unbound interior light: " + id);
            continue;
        }
        (*lamp)["enabled"] = enabled;
        if (tint) (*lamp)["color"] = color;
        for (const char* field : {"intensity", "radius"})
            if (control.contains(field)) (*lamp)[field] = control.at(field);
        // Reuse the normal shape decoder, including spot, emitter and
        // character-response restrictions. Leave the light's pose intact.
        for (const char* field : {"falloff", "falloffExponent", "specularScale"})
            if (control.contains(field)) (*lamp)["shape"][field] = control.at(field);
    }
}

// Lower versioned settings into the normal render-component, light and post
// paths. Only the expanded runtime document receives the derived world node.
inline void expandScenario(Json& document) {
    if (!document.contains("lightingScenario")) return;
    const auto& scenario = document.at("lightingScenario");
    if (!scenario.is_object() || !scenario.at("schemaVersion").is_number_integer() || scenario.at("schemaVersion") != 1)
        throw std::invalid_argument("Unsupported lightingScenario version");
    const auto preset = scenario.value("preset", std::string{});
    auto& settings = document["renderSettings"];
    if (settings.is_null()) settings = Json::object();
    if (!document.contains("lights")) document["lights"] = Json::array();
    if (!document.at("lights").is_array()) throw std::invalid_argument("Expected an array of lights");
    if (scenario.contains("irradianceIntensity")) {
        if (!document.contains("irradianceVolume") || !document.at("irradianceVolume").is_object())
            throw std::invalid_argument("lightingScenario.irradianceIntensity requires an irradianceVolume");
        document["irradianceVolume"]["intensity"] = number(scenario.at("irradianceIntensity"), 0, 16);
    }
    if (scenario.contains("renderSettings")) {
        const auto& overrides = scenario.at("renderSettings");
        if (!overrides.is_object()) throw std::invalid_argument("Expected lightingScenario.renderSettings");
        for (const auto& [key, value] : overrides.items()) {
            if (!isPostControl(key) && key != "exposure" && key != "shadowDistance" &&
                key != "shadowRadius" && key != "shadowFilter" && key != "faceSoftness" && key != "nprLighting")
                throw std::invalid_argument("Unknown lighting scenario control: " + key);
            settings[key] = value;
        }
    }
    const std::string root = kRoot;
    Json components = Json::object();
    if (scenario.contains("sky")) applySky(document, components, scenario.at("sky"), preset);
    if (scenario.contains("interiorLights")) applyInteriorLights(document, scenario.at("interiorLights"));
    for (const bool fill : {false, true}) {
        const auto* key = fill ? "characterFill" : "mainLight";
        if (!scenario.contains(key)) continue;
        const auto& main = scenario.at(key);
        if (!main.is_object()) throw std::invalid_argument("Expected a directional light");
        auto direction = triple(main.value("direction", Json::array({0, -1, 0})), -1e6F, 1e6F);
        const float length = std::hypot(direction[0], direction[1], direction[2]);
        if (length < 1e-6F) throw std::invalid_argument("Degenerate main light direction");
        for (auto& component : direction) component /= length;
        if (!fill && scenario.contains("sky") && !scenario.at("sky").contains("cloudLightDirection"))
            components[scene::SkyLayer::kTypeId]["data"]["cloudLightDirection"] = direction;
        if (!fill && main.value("replaceDirectional", false))
            for (auto& light : document["lights"])
                if (light.contains("shape") && light.at("shape").value("type", "") == "directional")
                    light["enabled"] = false;
        Json shape = {{"type", "directional"}, {"direction", direction}};
        if (fill) shape["receivers"] = {{"schemaVersion", 1}, {"surfaces", false}, {"characters", true}};
        document["lights"].push_back({{"id", fill ? kFill : kRoot}, {"nodeId", root}, {"color", emitterColour(main)},
            {"intensity", number(main.value("intensity", Json(1)), 0, 64)},
            {"shape", std::move(shape)}});
        settings["sceneLighting"] = true;
    }
    if (scenario.contains("mainLight") || scenario.contains("characterFill") || !components.empty()) {
        components["azure.transform"] = {{"type", "azure.transform"}, {"version", 1}, {"data", Json::object()}};
        document.at("nodes").push_back({{"id", root}, {"components", std::move(components)}});
    }
}
} // namespace azurerender::lighting
