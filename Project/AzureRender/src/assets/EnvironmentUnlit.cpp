#include "assets/EnvironmentUnlit.hpp"

#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace azurerender {
std::array<float, 3> EnvironmentUnlit::baseMultiplier(const std::array<float, 3>& radiance) const noexcept {
    const float length = std::hypot(radiance[0], radiance[1], radiance[2]);
    auto response = radiance;
    for (auto& channel : response) {
        const float unit = length > 0.F ? channel / length : 0.F;
        const float light = (1.F - normalizeLight) * channel + normalizeLight * unit;
        channel = baseIntensity * ((1.F - lightMix) + lightMix * light);
    }
    return response;
}

EnvironmentUnlit EnvironmentUnlit::read(const nlohmann::json& profile, const std::string& alphaMode,
                                        const std::string& context) {
    const auto error = [&](const std::string& text) {
        return std::invalid_argument(context + " environmentUnlit: " + text);
    };
    if (!profile.is_object() || !profile.contains("class") || profile.at("class") != "environment" ||
        !profile.contains("schemaVersion") || !profile.at("schemaVersion").is_number_integer() ||
        profile.at("schemaVersion") != 2 || !profile.contains("environmentUnlit"))
        throw error("expected version 2 environment material");
    for (const auto& field : profile.items()) {
        const auto& key = field.key();
        if (key != "class" && key != "schemaVersion" && key != "environmentUnlit" &&
            key != "radianceScale" && key != "displayTransform")
            throw error("conflicting field " + key);
    }
    if (alphaMode != "OPAQUE" && alphaMode != "MASK")
        throw error("expected OPAQUE or MASK");
    const auto& data = profile.at("environmentUnlit");
    if (!data.is_object() || !data.contains("schemaVersion") || !data.at("schemaVersion").is_number_integer() ||
        data.at("schemaVersion") != 1)
        throw error("expected surface version 1");

    EnvironmentUnlit result;
    for (const auto& field : data.items()) {
        const auto& key = field.key();
        const auto& value = field.value();
        if (key == "schemaVersion") continue;
        if (key == "vertexColor") {
            if (!value.is_boolean()) throw error("expected a boolean vertexColor");
            result.vertexColor = value.get<bool>();
            continue;
        }
        if (!value.is_number()) throw error("expected number for " + key);
        const double number = value.get<double>();
        if (!std::isfinite(number) || number < 0 || number > (key == "baseIntensity" ? 16. : 1.))
            throw error("out of range " + key);
        const auto v = static_cast<float>(number);
        if (key == "lightMix") result.lightMix = v;
        else if (key == "normalizeLight") result.normalizeLight = v;
        else if (key == "baseIntensity") result.baseIntensity = v;
        else if (key == "ditherFade") {
            if (alphaMode != "MASK") throw error("ditherFade requires MASK");
            result.ditherFade = v;
        } else throw error("unexpected field " + key);
    }
    return result;
}
} // namespace azurerender
