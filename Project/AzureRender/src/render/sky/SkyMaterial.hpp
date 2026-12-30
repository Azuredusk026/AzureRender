#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace azurerender {
struct SkyImages {
    static constexpr std::size_t skyCoordinates = 11, cloudCoordinates = 12;
    static constexpr bool isCoordinateMap(std::size_t i) {
        return i == skyCoordinates || i == cloudCoordinates;
    }
    static constexpr std::array<const char*, 13> names{"starMap",
                                                       "galaxyMap",
                                                       "galaxyStarMap",
                                                       "galaxyVariationMap",
                                                       "lightScatteringMap",
                                                       "cloudTexture",
                                                       "cirrusCloudTexture",
                                                       "altocumulusCloudTexture",
                                                       "cirrostratusCloudTexture",
                                                       "chemtrailsTexture",
                                                       "fogVariationTexture",
                                                       "skyDomeUvOffsetMap",
                                                       "cloudDomeUvOffsetMap"};
    std::array<std::string, names.size()> assets;
    std::array<bool, names.size()> srgb{};
    std::array<bool, names.size()> authoredMips{};
    std::array<bool, names.size()> nearestMip{};
    std::array<std::filesystem::path, names.size()> files;
    std::uint32_t maxDimension = 2048;
    std::string fingerprint;
};

// All colours are scene linear. These objects are immutable once published.
// Variants share image ownership. Changing a variant never uploads a texture.
struct SkyMaterial {
    using RGB = std::array<float, 3>;
    using RGBA = std::array<float, 4>;
    // Independent stereographic UV transforms for the sky and cloud shells.
    // A zero horizon radius keeps the angular projection.
    struct Dome {
        std::array<float, 2> center{.5F, .5F};
        float radius = 0, rotationDegrees = 0;
        // Zero follows the view. A positive radius anchors the dome in world space.
        RGB worldCenter{};
        float worldRadius = 0;
    };
    struct Atmosphere {
        RGB filter{1, 1, 1}, stars{}, scatter{}, galaxyLow{}, galaxyMid{}, galaxyHigh{};
        float saturation = 1, value = 0, exponent = 1, galaxyIntensity = 0;
        Dome dome;
        float starTiling = 1;
        RGB galaxyTiling{1, 1, 1};
    } sky;
    struct Clouds {
        RGB filter{1, 1, 1}, sunFilter{1, 1, 1};
        float coverage = 0, mainScale = 1, detailScale = 2, detailAmount = 0;
        float thickness = 1, cohesion = .5F;
        float cirrus = 0, altocumulus = 0, cirrostratus = 0, chemtrails = 0;
        float altoScale = 1;
        Dome dome;
        float cutoff = .5F;
    } clouds;
    struct Fog {
        RGB flareColor{}, oppositeFlareColor{};
        float flareIntensity = 0, flareFalloff = 1, flareSquish = 1;
        std::array<RGBA, 5> colors{};
        std::array<float, 4> distances{5, 10, 20, 40};
        float density = 0, intensity = 1, height = .5F, smoothness = .5F;
        float variationAmount = 0, variationScale = 1, variationDistance = 40;
    } fog;
    std::shared_ptr<const SkyImages> images;
};

template <class T, class Visit> void visitSkyMaterial(T& material, Visit&& visit) {
    const auto visitDome = [&](const char* group, auto& dome) {
        visit(group, "domeCenter", dome.center, 0, 1);
        visit(group, "domeRadius", dome.radius, 0, 2);
        visit(group, "domeRotationDegrees", dome.rotationDegrees, -360, 360);
        visit(group, "domeWorldCenter", dome.worldCenter, -1e7F, 1e7F);
        visit(group, "domeWorldRadius", dome.worldRadius, 0, 1e7F);
    };
    auto& s = material.sky;
    visitDome("sky", s.dome);
    visit("sky", "starTiling", s.starTiling, .01F, 64);
    visit("sky", "galaxyTiling", s.galaxyTiling, .01F, 64);
    visit("sky", "filter", s.filter, 0, 16);
    visit("sky", "stars", s.stars, 0, 256);
    visit("sky", "scatter", s.scatter, 0, 64);
    visit("sky", "galaxyLow", s.galaxyLow, 0, 64);
    visit("sky", "galaxyMid", s.galaxyMid, 0, 64);
    visit("sky", "galaxyHigh", s.galaxyHigh, 0, 64);
    visit("sky", "saturation", s.saturation, 0, 4);
    visit("sky", "value", s.value, -1, 4);
    visit("sky", "exponent", s.exponent, .01F, 32);
    visit("sky", "galaxyIntensity", s.galaxyIntensity, 0, 64);
    auto& c = material.clouds;
    visitDome("clouds", c.dome);
    visit("clouds", "cutoff", c.cutoff, 0, 1);
    visit("clouds", "filter", c.filter, 0, 16);
    visit("clouds", "sunFilter", c.sunFilter, 0, 16);
    visit("clouds", "coverage", c.coverage, 0, 4);
    visit("clouds", "mainScale", c.mainScale, .01F, 256);
    visit("clouds", "detailScale", c.detailScale, .01F, 256);
    visit("clouds", "detailAmount", c.detailAmount, 0, 100);
    visit("clouds", "cohesion", c.cohesion, 0, 1);
    visit("clouds", "thickness", c.thickness, .01F, 64);
    visit("clouds", "cirrus", c.cirrus, 0, 4);
    visit("clouds", "altocumulus", c.altocumulus, 0, 4);
    visit("clouds", "cirrostratus", c.cirrostratus, 0, 4);
    visit("clouds", "chemtrails", c.chemtrails, 0, 4);
    visit("clouds", "altoScale", c.altoScale, .01F, 256);
    auto& f = material.fog;
    visit("fog", "flareColor", f.flareColor, 0, 256);
    visit("fog", "oppositeFlareColor", f.oppositeFlareColor, 0, 256);
    visit("fog", "flareIntensity", f.flareIntensity, 0, 16);
    visit("fog", "flareFalloff", f.flareFalloff, .01F, 512);
    visit("fog", "flareSquish", f.flareSquish, .01F, 64);
    visit("fog", "color1", f.colors[0], 0, 64);
    visit("fog", "color2", f.colors[1], 0, 64);
    visit("fog", "color3", f.colors[2], 0, 64);
    visit("fog", "color4", f.colors[3], 0, 64);
    visit("fog", "color5", f.colors[4], 0, 64);
    visit("fog", "distances", f.distances, .001F, 1e6F);
    visit("fog", "density", f.density, 0, 16);
    visit("fog", "intensity", f.intensity, 0, 64);
    visit("fog", "height", f.height, .001F, 2);
    visit("fog", "smoothness", f.smoothness, 0, 1);
    visit("fog", "variationAmount", f.variationAmount, 0, 1);
    visit("fog", "variationScale", f.variationScale, .001F, 1024);
    visit("fog", "variationDistance", f.variationDistance, .001F, 1e6F);
}
inline void validateSkyMaterial(const SkyMaterial& material) {
    visitSkyMaterial(material, [](const char* group, const char* field, const auto& value, float lo, float hi) {
        const auto check = [&](float x) {
            if (!std::isfinite(x) || x < lo || x > hi)
                throw std::invalid_argument(std::string("Invalid skyMaterial.") + group + "." + field);
        };
        if constexpr (std::is_arithmetic_v<std::decay_t<decltype(value)>>)
            check(value);
        else
            for (float x : value)
                check(x);
    });
    const auto& d = material.fog.distances;
    for (std::size_t i = 1; i < d.size(); ++i)
        if (d[i] <= d[i - 1]) throw std::invalid_argument("Sky fog distances must increase");
    for (const auto& color : material.fog.colors)
        if (color[3] > 1) throw std::invalid_argument("Sky fog alpha exceeds 1");
    if (!material.images) throw std::invalid_argument("Missing skyMaterial images");
    const auto& images = *material.images;
    if (images.maxDimension < 64 || images.maxDimension > 8192)
        throw std::invalid_argument("Invalid skyMaterial texture limit");
    if (images.srgb[SkyImages::skyCoordinates] || images.srgb[SkyImages::cloudCoordinates])
        throw std::invalid_argument("Sky dome coordinates require linear RGBA8 data");
    for (std::size_t i = 0; i < images.assets.size(); ++i) {
        if ((images.authoredMips[i] || images.nearestMip[i]) &&
            (SkyImages::isCoordinateMap(i) || images.assets[i].empty()))
            throw std::invalid_argument("Sky mip options require a bound intensity map");
    }
    if (std::none_of(images.assets.begin(), images.assets.end(), [](const auto& x) { return !x.empty(); }))
        throw std::invalid_argument("Expected at least one sky image");
    if (material.clouds.coverage > 0 && material.clouds.dome.radius == 0 && images.assets[5].empty())
        throw std::invalid_argument("Sky coverage requires cloudTexture");
}
} // namespace azurerender
