#pragma once
#include "render/sky/SkyMaterial.hpp"
#include <nlohmann/json.hpp>

namespace azurerender {
inline nlohmann::json encodeSkyMaterial(const SkyMaterial& material) {
    validateSkyMaterial(material);
    const auto& images = *material.images;
    nlohmann::json data{{"schemaVersion", 1}, {"maxDimension", images.maxDimension}};
    for (std::size_t i = 0; i < images.assets.size(); ++i) {
        if (images.assets[i].empty()) continue;
        auto& entry = data["maps"][SkyImages::names[i]];
        entry = {{"asset", images.assets[i]}};
        if (images.srgb[i]) entry["srgb"] = true;
        if (images.authoredMips[i]) entry["authoredMips"] = true;
        if (images.nearestMip[i]) entry["mipFilter"] = "nearest";
    }
    visitSkyMaterial(material, [&](const char* group, const char* key, const auto& field, float, float) {
        data[group][key] = field;
    });
    // Keep the v1 representation of camera-relative skies stable.
    const auto omitDefaultAnchor = [&](const char* group, const SkyMaterial::Dome& dome) {
        if (dome.worldRadius != 0 || dome.worldCenter != SkyMaterial::RGB{}) return;
        data[group].erase("domeWorldCenter");
        data[group].erase("domeWorldRadius");
    };
    omitDefaultAnchor("sky", material.sky.dome);
    omitDefaultAnchor("clouds", material.clouds.dome);
    return data;
}
inline std::shared_ptr<const SkyMaterial> decodeSkyMaterial(const nlohmann::json& data) {
    if (!data.is_object() || !data.at("schemaVersion").is_number_integer() || data.at("schemaVersion") != 1 ||
        !data.at("maps").is_object())
        throw std::invalid_argument("Invalid skyMaterial version or maps");
    auto result = std::make_shared<SkyMaterial>();
    auto images = std::make_shared<SkyImages>();
    result->images = images;
    if (data.contains("maxDimension")) {
        const auto& limit = data.at("maxDimension");
        if (!limit.is_number_integer() || limit < 64 || limit > 8192)
            throw std::invalid_argument("Invalid skyMaterial texture limit");
        images->maxDimension = limit.get<std::uint32_t>();
    }
    for (const auto& [name, binding] : data.at("maps").items()) {
        const auto& names = SkyImages::names;
        auto slot = std::find(names.begin(), names.end(), name);
        if (slot == names.end() || !binding.is_object() || !binding.contains("asset") ||
            binding.size() != 1 + binding.count("srgb") + binding.count("authoredMips") + binding.count("mipFilter") ||
            (binding.contains("srgb") && !binding.at("srgb").is_boolean()) ||
            (binding.contains("authoredMips") && !binding.at("authoredMips").is_boolean()) ||
            (binding.contains("mipFilter") && binding.at("mipFilter") != "nearest" &&
             binding.at("mipFilter") != "linear") || !binding.at("asset").is_string() ||
            binding.at("asset") == "" ||
            binding.at("asset").get_ref<const std::string&>().find('\0') != std::string::npos)
            throw std::invalid_argument("Invalid skyMaterial map: " + name);
        const auto i = std::size_t(slot - names.begin());
        images->srgb[i] = binding.value("srgb", false);
        images->authoredMips[i] = binding.value("authoredMips", false);
        images->nearestMip[i] = binding.value("mipFilter", std::string("linear")) == "nearest";
        images->assets[i] = binding.at("asset").get<std::string>();
    }
    std::size_t authored = 0, decoded = 0;
    for (const auto& [group, block] : data.items()) {
        if (group == "schemaVersion" || group == "maps" || group == "maxDimension") continue;
        if ((group != "sky" && group != "clouds" && group != "fog") || !block.is_object())
            throw std::invalid_argument("Invalid skyMaterial group: " + group);
        authored += block.size();
    }
    visitSkyMaterial(*result, [&](const char* group, const char* key, auto& field, float, float) {
        if (!data.contains(group) || !data.at(group).contains(key)) return;
        const auto& v = data.at(group).at(key);
        using Field = std::decay_t<decltype(field)>;
        if constexpr (std::is_arithmetic_v<Field>) {
            if (!v.is_number()) throw std::invalid_argument(std::string("Expected skyMaterial number: ") + key);
        } else if (!v.is_array() || v.size() != field.size() ||
                   !std::all_of(v.begin(), v.end(), [](const auto& x) { return x.is_number(); }))
            throw std::invalid_argument(std::string("Invalid skyMaterial vector: ") + key);
        field = v.get<Field>();
        ++decoded;
    });
    if (decoded != authored) throw std::invalid_argument("Unknown skyMaterial parameter");
    validateSkyMaterial(*result);
    return result;
}
} // namespace azurerender
