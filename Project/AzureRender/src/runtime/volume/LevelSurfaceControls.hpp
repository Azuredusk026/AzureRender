#pragma once
#include "render/features/face_sdf/FaceSdfSettings.hpp"
#include "render/features/layered2d/Layered2DSettings.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace azurerender {
inline nlohmann::json encodeLayered2DSettings(const Layered2DSettings& value) {
    nlohmann::json result = nlohmann::json::object();
    if (value.view) result["layeredView"] = value.view;
    if (value.light != 1.F) result["layeredLight"] = value.light;
    if (value.weather != 1.F) result["layeredWeather"] = value.weather;
    if (value.blur != 1.F) result["layeredBlur"] = value.blur;
    return result;
}

inline void decodeLayered2DSettings(Layered2DSettings& layers, const nlohmann::json& data) {
    if (data.contains("layeredView")) {
        const auto& view = data.at("layeredView");
        if (!view.is_number_integer() || view < 0 || view > 6) throw std::invalid_argument("Invalid 2D view");
        layers.view = view.get<unsigned>();
    }
    const auto layered = [&](const char* name, float& targetValue) {
        if (!data.contains(name)) return;
        const auto& value = data.at(name);
        if (!value.is_number() || !std::isfinite(value.get<double>()) || value < 0 || value > 2)
            throw std::invalid_argument(std::string("Invalid 2D scale: ") + name);
        targetValue = value.get<float>();
    };
    layered("layeredLight", layers.light);
    layered("layeredWeather", layers.weather);
    layered("layeredBlur", layers.blur);
}

inline nlohmann::json encodeFaceSdfSettings(const FaceSdfSettings& face) {
    const FaceSdfSettings defaults{};
    nlohmann::json result = {
        {"faceSdf", face.enabled}, {"faceThreshold", face.threshold}, {"faceSoftness", face.softness}};
    if (face.mirrorHorizontal != defaults.mirrorHorizontal) result["faceMirror"] = face.mirrorHorizontal;
    if (face.noseShadowStrength != defaults.noseShadowStrength) result["noseShadow"] = face.noseShadowStrength;
    if (face.jawShadowStrength != defaults.jawShadowStrength) result["jawShadow"] = face.jawShadowStrength;
    if (face.shadowColor != defaults.shadowColor) result["faceShadowColor"] = face.shadowColor;
    return result;
}

inline void decodeFaceSdfSettings(FaceSdfSettings& face, const nlohmann::json& data) {
    const auto read = [&](const char* key, auto& target) {
        auto it = data.find(key);
        if (it == data.end()) return;
        if constexpr (std::is_same_v<std::decay_t<decltype(target)>, bool>) {
            if (!it->is_boolean()) throw std::invalid_argument(std::string("Invalid face flag: ") + key);
        } else if (!it->is_number()) {
            throw std::invalid_argument(std::string("Invalid face parameter: ") + key);
        }
        it->get_to(target);
    };
    read("faceSdf", face.enabled);
    read("faceMirror", face.mirrorHorizontal);
    read("faceThreshold", face.threshold);
    read("faceSoftness", face.softness);
    read("noseShadow", face.noseShadowStrength);
    read("jawShadow", face.jawShadowStrength);
    if (const auto it = data.find("faceShadowColor"); it != data.end()) {
        if (!it->is_array() || it->size() != face.shadowColor.size())
            throw std::invalid_argument("Invalid faceShadowColor channel count");
        for (std::size_t i = 0; i < face.shadowColor.size(); ++i) {
            if (!it->at(i).is_number()) throw std::invalid_argument("Invalid faceShadowColor channel");
            face.shadowColor[i] = it->at(i).get<float>();
        }
    }
    face.validate();
}
} // namespace azurerender
