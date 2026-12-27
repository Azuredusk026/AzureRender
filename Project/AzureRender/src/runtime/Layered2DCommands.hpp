#pragma once

#include "assets/Layered2DState.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace azurerender {

// The script bridge accepts dense arrays. Use one transaction per animation sample
// so a bad pose, light or grade cannot publish a partial frame.
inline void applyLayered2DCommands(const Layered2DScene& scene, Layered2DState& target,
                                   const nlohmann::json& commands) {
    if (!commands.is_array() || commands.empty() || commands.size() > 320)
        throw std::invalid_argument("ui_layers expects 1..320 commands");
    auto candidate = target;
    for (const auto& row : commands) {
        if (!row.is_array() || row.empty() || !row[0].is_string())
            throw std::invalid_argument("ui_layers requires a command name");
        const auto& name = row[0].get_ref<const std::string&>();
        const auto require = [&](bool ok) {
            if (!ok) throw std::invalid_argument("Invalid ui_layers command: " + name);
        };
        const auto value = [&](std::size_t index, double low, double high) {
            require(index < row.size() && row[index].is_number());
            const double number = row[index].get<double>();
            require(std::isfinite(number) && number >= low && number <= high);
            return static_cast<float>(number);
        };
        const auto integer = [&](std::size_t index, std::size_t limit) {
            require(row[index].is_number_integer() && row[index] >= 0 && row[index] < limit);
            return row[index].get<unsigned>();
        };
        auto& post = candidate.post;
        if (name == "reset") {
            require(&row == &commands.front() && row.size() == 1);
            candidate = {};
        } else if (name == "camera") {
            require(row.size() == 3);
            candidate.camera = {value(1, -100000, 100000), value(2, -100000, 100000)};
        } else if (name == "projection") {
            require(row.size() == 4);
            candidate.projection = {value(1, -100000, 100000), value(2, -100000, 100000), value(3, 0, 1)};
        } else if (name == "pose" || name == "motion") {
            require(row.size() == (name == "pose" ? 7u : 4u) && row[1].is_string());
            const auto& id = row[1].get_ref<const std::string&>();
            const auto found = std::find_if(scene.items.begin(), scene.items.end(),
                [&](const auto& item) { return item.id == id; });
            require(found != scene.items.end());
            if (name == "motion") {
                candidate.motion[id] = {value(2, 0, 128), value(3, 0, 128)};
                continue;
            }
            candidate.poses[id] = {{value(2, -100000, 100000), value(3, -100000, 100000)},
                                    value(4, 0, 1), value(5, .01, 100), integer(6, found->variants.size() + 1)};
        } else if (name == "lightColor") {
            require(row.size() == 6);
            candidate.lightColors[integer(1, scene.lights.size())] =
                {value(2, 0, 8), value(3, 0, 8), value(4, 0, 8), value(5, 0, 32)};
        } else if (name == "light") {
            require(row.size() == 5);
            const auto index = integer(1, scene.lights.size());
            auto& v = candidate.lightVectors[index];
            v = {value(2, -100000, 100000), value(3, -100000, 100000), value(4, -100000, 100000)};
            require(scene.lights[index].range > 0 || std::hypot(v[0], v[1], v[2]) >= 1e-5F);
        } else if (name == "tint" || name == "gradeLift" || name == "gradeGamma" || name == "ambient") {
            require(row.size() == 4);
            const auto rgb = [&](double low, double high) {
                return std::array<float, 3>{value(1, low, high), value(2, low, high), value(3, low, high)};
            };
            if (name == "tint") post.tint = rgb(0, 2);
            else if (name == "ambient") candidate.ambient = rgb(0, 8);
            else if (name == "gradeLift") post.lift = rgb(-1, 1);
            else post.gamma = rgb(.2, 4);
        } else if (name == "whiteBalance") {
            require(row.size() == 3);
            post.whiteBalance = std::array<float, 2>{value(1, -100, 100), value(2, -100, 100)};
        } else {
            require(row.size() == 2);
            if (name == "zoom") candidate.zoom = value(1, .01, 100);
            else if (name == "time") candidate.seconds = value(1, 0, 86400);
            else if (name == "temperature") candidate.temperature = value(1, 1500, 15000);
            else if (name == "lightScale") candidate.lightScale = value(1, 0, 8);
            else if (name == "focus") candidate.focus = value(1, 0, 1);
            else if (name == "aperture") candidate.aperture = value(1, 0, 32);
            else if (name == "rain") candidate.rain = value(1, 0, 1);
            else if (name == "beams") candidate.beams = value(1, 0, 1);
            else if (name == "bokeh") candidate.bokeh = value(1, 0, 1);
            else if (name == "ripple") candidate.ripple = value(1, 0, 1);
            else if (name == "lensRain") post.lensRain = value(1, 0, 1);
            else if (name == "lensRipple") post.lensRipple = value(1, 0, 1);
            else if (name == "lensRadius") post.lensRadius = value(1, 0, 12);
            else if (name == "lensWeatherFirst") {
                require(row[1].is_boolean());
                post.lensWeatherFirst = row[1].get<bool>();
            }
            else if (name == "layeredLight") post.layeredLight = value(1, 0, 2);
            else if (name == "layeredWeather") post.layeredWeather = value(1, 0, 2);
            else if (name == "layeredBlur") post.layeredBlur = value(1, 0, 2);
            else if (name == "exposure") post.exposure = value(1, -8, 8);
            else if (name == "saturation") post.saturation = value(1, 0, 2);
            else if (name == "contrast") post.contrast = value(1, 0, 2);
            else if (name == "vignetteStrength") post.vignetteStrength = value(1, 0, 1);
            else if (name == "lutContribution") post.lutContribution = value(1, 0, 1);
            else if (name == "bloomStrength") post.bloomStrength = value(1, 0, 2);
            else if (name == "bloomThreshold") post.bloomThreshold = value(1, 0, 8);
            else if (name == "bloomSoftKnee") post.bloomSoftKnee = value(1, 0, 1);
            else if (name == "bloomScatter") post.bloomScatter = value(1, 0, 1);
            else throw std::invalid_argument("Unknown ui_layers command: " + name);
        }
    }
    target = std::move(candidate);
}

} // namespace azurerender
