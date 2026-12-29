#pragma once

#include "assets/Layered2DProjection.hpp"
#include "runtime/Layered2DFrame.hpp"
#include <set>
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
    const bool hasTransition = commands.is_array() && !commands.empty() && commands.back().is_array() &&
                               !commands.back().empty() && commands.back()[0] == "transition";
    const auto count = commands.size() - (hasTransition ? 1u : 0u);
    const bool regionBatch = commands.is_array() && count && commands[count-1].is_array() &&
                             !commands[count-1].empty() && commands[count-1][0] == "regions";
    if (!commands.is_array() || commands.empty() || count > (regionBatch ? 321u : 320u))
        throw std::invalid_argument("Expected up to 320 commands, optional regions and screen transition");
    auto candidate = target;
    bool hasRegions = false, hasFrame = false;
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
        } else if (name == "frame") {
            require(!hasFrame && commands.front()[0]=="reset" && row.size()==4 && row[1].is_array() &&
                    row[1].size()<=scene.items.size() && row[2].is_array() && row[2].size()==4 &&
                    row[3].is_array() && row[3].size()==4);
            hasFrame=true;
            const auto reference=row[2].get<Layered2DFrame::Rect>();
            Layered2DFrame::apply(scene,candidate,row[1].get<std::vector<std::string>>(),reference,reference,
                                  row[3].get<Layered2DFrame::Rect>());
        } else if (name == "regions") {
            require(!hasRegions && regionBatch && &row == &commands[count-1] && row.size() <= 257);
            // A render-only scene has no RmlUi document to own pointer targets.
            require(row.size() == 1 || !scene.ui.empty());
            hasRegions = true;
            candidate.regions.clear();
            std::set<std::string> ids;
            for (std::size_t i = 1; i < row.size(); ++i) {
                const auto& r = row[i];
                require(r.is_array() && r.size() == 7 && r[0].is_string() && r[1].is_string() && r[6].is_string());
                Layered2DRegion region{r[0].get<std::string>(), r[1].get<std::string>(), r[6].get<std::string>()};
                require(!region.id.empty() && region.id.size() <= 64 && ids.insert(region.id).second &&
                        region.id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos &&
                        region.label.size() <= 256 && region.label.find('\0') == std::string::npos);
                require(region.layer.empty() || std::any_of(scene.items.begin(), scene.items.end(),
                    [&](const auto& item) { return item.id == region.layer; }));
                for (unsigned j = 0; j < 4; ++j) {
                    require(r[j+2].is_number());
                    region.rect[j] = r[j+2].get<float>();
                }
                require(Layered2DProjection::valid(region.rect, scene.size));
                candidate.regions.push_back(std::move(region));
            }
        } else if (name == "transition") {
            require(&row == &commands.back() && row.size() == 7 && row[1].is_string() && row[5].is_string());
            Layered2DTransition fx;
            fx.mode = Layered2DTransition::parse(row[1].get_ref<const std::string&>());
            fx.progress = value(2, 0, 1);
            fx.amount = value(3, 0, 1);
            fx.softness = value(4, .001, .5);
            fx.rule = row[5].get<std::string>();
            require(fx.rule.empty() || std::find(scene.rules.begin(), scene.rules.end(), fx.rule) != scene.rules.end());
            require(fx.mode != Layered2DTransition::Mode::Wipe || !fx.rule.empty());
            const auto& before = row[6];
            require(before.is_array() && !before.empty() && before.size() <= 320 && before[0] == nlohmann::json::array({"reset"}));
            for (const auto& key : before)
                require(key.is_array() && !key.empty() && key[0] != "transition" && key[0] != "regions");
            auto snapshot = std::make_shared<Layered2DState>();
            applyLayered2DCommands(scene, *snapshot, before);
            require(snapshot->seconds.has_value());
            fx.outgoing = std::move(snapshot);
            candidate.transition = std::move(fx);
        } else if (name == "camera") {
            require(row.size() == 3);
            candidate.camera = {value(1, -100000, 100000), value(2, -100000, 100000)};
        } else if (name == "projection") {
            require(row.size() == 4);
            candidate.projection = {value(1, -100000, 100000), value(2, -100000, 100000), value(3, 0, 1)};
        } else if (name == "particle") {
            require(row.size() == 3 && row[1].is_string());
            const auto& id = row[1].get_ref<const std::string&>();
            require(std::any_of(scene.particles.begin(), scene.particles.end(),
                [&](const auto& emitter) { return emitter.id == id; }));
            candidate.particleOpacity[id] = value(2, 0, 1);
        } else if (name == "pose" || name == "motion" || name == "deform") {
            require(row.size() == (name == "pose" ? 7u : name == "motion" ? 4u : 6u) && row[1].is_string());
            const auto& id = row[1].get_ref<const std::string&>();
            const auto found = std::find_if(scene.items.begin(), scene.items.end(),
                [&](const auto& item) { return item.id == id; });
            require(found != scene.items.end());
            if (name == "deform") {
                candidate.deform[id] = {value(2, 0, 128), value(3, 0, 128), value(4, 0, 16), value(5, -1000, 1000)};
                continue;
            }
            if (name == "motion") {
                candidate.motion[id] = {value(2, 0, 128), value(3, 0, 128)};
                continue;
            }
            require(!hasFrame);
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
