#pragma once

#include "assets/ToonEmissionTrack.hpp"

#include <cmath>
#include <limits>
#include <nlohmann/json.hpp>
#include <stdexcept>

inline nlohmann::json checkToonEmissionTrack() {
    using Track = azurerender::ToonEmissionTrack;
    using Json = nlohmann::json;
    const auto require = [](bool ok) {
        if (!ok) throw std::runtime_error("Unexpected toon emission track result");
    };
    const auto read = [](const Json& source) { return Track::read(source, "test"); };
    const auto reject = [&](const Json& source) {
        try { (void)read(source); }
        catch (const std::invalid_argument& e) {
            require(std::string(e.what()).find("stylizedToon.emissionColorTrack") != std::string::npos);
            return;
        }
        require(false);
    };
    const Track::Color first{0, .25F, 1}, last{1, .75F, 0};
    const Json linear{{"colorSpace", "linear"}, {"loop", false}, {"interpolation", "linear"},
                      {"keys", Json::array({Json{{"time", 0}, {"value", first}},
                                            Json{{"time", 2}, {"value", last}}})}};
    auto input = linear;
    const auto ramp = read(input);
    require(ramp.binding() == Track::Binding::Material);
    input["restColor"] = {.5, 0, 1};
    reject(input);
    input["binding"] = "renderer";
    require(read(input).restColor() == Track::Color{.5F, 0.F, 1.F});
    input["colorSpace"] = "srgb";
    require(std::abs(read(input).restColor()[0] - .21404114F) < 1e-6F);
    input["colorSpace"] = "linear";
    input["restColor"] = {-1, 0, 1};
    reject(input);
    input.erase("restColor");
    require(read(input).binding() == Track::Binding::Renderer);
    input["binding"] = "global";
    reject(input);
    input["binding"] = false;
    reject(input);
    input["binding"] = "material";
    require(read(input).binding() == Track::Binding::Material);
    require(ramp.sample(-1) == first && ramp.sample(3) == last);
    require(ramp.sample(1) == Track::Color{.5F, .5F, .5F});
    input["interpolation"] = "step";
    input["keys"].push_back({{"time", 3}, {"value", first}});
    const auto steps = read(input);
    require(steps.sample(1.999) == first && steps.sample(2) == last && steps.sample(3) == first);
    input = linear;
    input["loop"] = true;
    input["offsetSeconds"] = -.5;
    input["colorSpace"] = "srgb";
    const auto encoded = read(input);
    require(encoded.sample(0) == encoded.sample(2) && encoded.sample(.5) == encoded.sample(100000000.5));
    for (float c : encoded.sample(1.5)) require(std::abs(c - .21404114F) < 1e-6F);
    input = linear;
    input["interpolation"] = "cubicSpline";
    reject(input);
    for (auto& k : input["keys"]) {
        k["inSlope"] = {0, 0, 0};
        k["outSlope"] = {0, 0, 0};
    }
    input["keys"][0]["outSlope"] = {1, 4, -4};
    input["keys"][1]["inSlope"] = {0, -4, 0};
    const auto cubic = read(input);
    require(cubic.sample(1) == Track::Color{.75F, 1, 0});
    input["interpolation"] = "linear";
    reject(input);
    for (const auto& field : linear.items()) {
        auto missing = linear;
        missing.erase(field.key());
        reject(missing);
    }
    for (const auto& overrideValue : Json::array({Json{{"loop", 1}}, Json{{"offsetSeconds", 86401}},
             Json{{"extra", true}}, Json{{"keys", Json::array()}}, Json{{"colorSpace", "rgb"}},
             Json{{"interpolation", "bezier"}}})) {
        input = linear;
        input.update(overrideValue);
        reject(input);
    }
    for (const auto& key : Json::array({Json{{"time", 0}}, Json{{"time", -1}}, Json{{"time", 86500}},
             Json{{"value", {true, 0, 1}}}, Json{{"value", {1, 0}}}, Json{{"value", {1.01, 0, 0}}},
             Json{{"value", {0, -1, 0}}}})) {
        input = linear;
        input["keys"][1].update(key);
        reject(input);
    }
    input = linear;
    input["keys"][0]["time"] = .01;
    reject(input);
    input = linear;
    input["keys"].push_back({{"time", 2.00000001}, {"value", first}});
    reject(input); // Distinct authored times collapse to one float.
    input = linear;
    for (unsigned i = 2; i < 257; ++i) input["keys"].push_back({{"time", i + 1}, {"value", first}});
    reject(input);
    bool rejected = false;
    try { (void)cubic.sample(std::numeric_limits<double>::infinity()); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected);
    return linear;
}
