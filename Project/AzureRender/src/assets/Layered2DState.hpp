#pragma once

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace azurerender {

struct Layered2DPose {
    std::array<float, 2> offset{};
    float opacity = 1, scale = 1;
    unsigned variant = 0; // 0 = base, 1..N = alternate images.
};

struct Layered2DRegion {
    std::string id, label, layer;
    std::array<float, 4> rect{};
};

struct Layered2DState;

// A transition owns a frozen, single-generation sample. It never reads a
// previously presented swapchain image, including after a seek or save restore.
struct Layered2DTransition {
    enum class Mode : unsigned { Dissolve, Wipe, Black, White, Chromatic, Blur };
    static constexpr std::array<std::string_view, 6> names{
        "dissolve", "wipe", "black", "white", "chromatic", "blur"};
    static Mode parse(std::string_view name) {
        for (unsigned i = 0; i < names.size(); ++i)
            if (names[i] == name) return static_cast<Mode>(i);
        throw std::invalid_argument("Unknown 2D transition");
    }
    Mode mode = Mode::Dissolve;
    float progress = 0, amount = 1, softness = .06F;
    std::string rule;
    std::shared_ptr<const Layered2DState> outgoing;
};

// Main thread presentation state. Recorders receive immutable draw data only.
struct Layered2DState {
    std::optional<Layered2DTransition> transition;
    std::vector<Layered2DRegion> regions;
    std::array<float, 2> camera{};
    // Canvas displacement per unit of depth, and the plane that stays fixed.
    std::array<float, 3> projection{};
    float lightScale = 1, zoom = 1;
    std::optional<float> seconds, temperature, focus, aperture, rain, ripple, beams, bokeh;
    std::optional<std::array<float, 3>> ambient;
    std::map<std::string, Layered2DPose> poses;
    std::map<std::string, std::array<float, 2>> motion;
    // Hair and surface amplitudes in canvas pixels, frequency multiplier, phase in radians.
    std::map<std::string, std::array<float, 4>> deform;
    std::map<std::string, float> particleOpacity;
    bool meshEnabled = true, particlesEnabled = true;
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
        std::array<float, 4> deform{0, 0, 1, 0};
        bool flipY = false;
    };
    struct Particle {
        enum class Kind : unsigned { Rain, Dust, Leaves };
        std::string id;
        Kind kind = Kind::Dust;
        unsigned seed = 0, count = 64;
        float depth = .5F, parallax = .5F, speed = 10, wind = 0, size = 3;
        std::array<float, 4> tint{1, 1, 1, 1};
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
    std::vector<Particle> particles;
    // Relative asset paths. Commands may only select predeclared rules.
    std::vector<std::string> rules;
};

} // namespace azurerender
