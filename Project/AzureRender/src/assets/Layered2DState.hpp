#pragma once

#include <array>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {

struct Layered2DPose {
    std::array<float, 2> offset{};
    float opacity = 1, scale = 1;
    unsigned variant = 0; // 0 = base, 1..N = alternate images.
};

// Main thread presentation state. Recorders receive immutable draw data only.
struct Layered2DState {
    std::array<float, 2> camera{};
    // Canvas displacement per unit of depth, and the plane that stays fixed.
    std::array<float, 3> projection{};
    float lightScale = 1, zoom = 1;
    std::optional<float> seconds, temperature, focus, aperture, rain, ripple, beams, bokeh;
    std::optional<std::array<float, 3>> ambient;
    std::map<std::string, Layered2DPose> poses;
    std::map<std::string, std::array<float, 2>> motion;
    // Optional per-light vectors in document order. A point uses canvas XYZ.
    std::map<unsigned, std::array<float, 3>> lightVectors;
    std::map<unsigned, std::array<float, 4>> lightColors;
    struct Post {
        std::optional<float> exposure, saturation, contrast, vignetteStrength, lutContribution;
        std::optional<float> bloomThreshold, bloomStrength, bloomSoftKnee, bloomScatter;
        std::optional<float> lensRain, lensRipple, lensRadius;
        std::optional<bool> lensWeatherFirst;
        std::optional<float> layeredLight, layeredWeather, layeredBlur;
        std::optional<std::array<float, 3>> tint, lift, gamma;
        std::optional<std::array<float, 2>> whiteBalance;
    } post;
};

struct Layered2DScene {
    struct Item {
        std::string id, image, normal, mask;
        std::vector<std::string> variants;
        std::array<float, 4> rect{}, tint{1, 1, 1, 1};
        float depth = 0, parallax = 0, rim = 0, emission = 0, sway = 0, breath = 0;
    };
    struct Light {
        std::array<float, 3> vector{}, color{};
        float range = 0, intensity = 1; // 0 range selects a directional light.
    };
    std::string ui;
    std::array<float, 2> size{}, camera{}, origin{0.25F, 0.1F};
    std::array<float, 3> ambient{1, 1, 1};
    float temperature = 6500, focus = .5F, aperture = 0;
    float rain = 0, ripple = 0, beams = 0, bokeh = 0;
    std::vector<Light> lights;
    std::vector<Item> items;
};

} // namespace azurerender
