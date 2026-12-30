#pragma once
#include "render/sky/SkyMaterial.hpp"

namespace azurerender::test {
// Two nonzero red levels repeated across both rows. Other channels differ
// deliberately so a colour map cannot silently masquerade as cloud tint.
inline std::shared_ptr<const SkyMaterial> skyFixture(const std::filesystem::path& assets, int layer) {
    auto images = std::make_shared<SkyImages>();
    for (auto i : {0, 5, 10}) {
        images->assets[i] = "third_person/fixture_hair_data.png";
        images->files[i] = assets / images->assets[i];
        images->srgb[i] = i != 5;
    }
    const auto useData = [&](std::size_t i) {
        images->assets[i] = images->assets[5];
        images->files[i] = images->files[5];
    };
    if (layer == 18) useData(SkyImages::skyCoordinates);
    if (layer == 19) {
        useData(SkyImages::cloudCoordinates);
        useData(6); // cirrus
    }
    auto material = std::make_shared<SkyMaterial>();
    material->images = std::move(images);
    material->sky.stars = {1, 0, 0};
    if (layer == 1) {
        for (auto& color : material->fog.colors)
            color = {0, 1, 0, 1};
        material->fog.height = 2;
        material->fog.density = 8;
        material->fog.intensity = 8;
        material->fog.variationAmount = .5F;
    } else if (layer == 2) {
        material->clouds.coverage = 2;
        material->clouds.thickness = 6;
    } else if (layer == 3) {
        // A uniform green medium isolates integral falloff from ramp
        // interpolation, cloud cover, texture samples and post grading.
        material->sky.stars = {};
        material->fog.density = 1.F;
        material->fog.height = 1.F;
        for (auto& color : material->fog.colors)
            color = {0, 1, 0, 1};
    } else if (layer == 4) {
        material->sky.stars = {};
        material->sky.dome.radius = .4F;
    } else if (layer == 5) {
        material->sky.stars = {};
        material->clouds.dome.radius = .3F;
        material->clouds.coverage = 2;
        material->clouds.cutoff = .3F;
    } else if (layer == 8 || layer == 9) {
        material->sky.stars = {};
        material->sky.dome.radius = .4F;
        material->fog.distances = {1, 2, 3, 5};
        material->fog.colors[3] = {0, 1, 0, .25F};
        material->fog.colors[4] = {0, 0, 1, 1};
        material->fog.height = .6F;
        material->fog.density = 1.F;
        material->fog.smoothness = layer == 8 ? .5F : 0.F;
    } else if (layer == 10 || layer == 11) {
        material->sky.stars = {};
        material->clouds.dome.radius = .3F;
        material->clouds.coverage = layer == 10 ? 1.F : 2.F;
        material->clouds.cohesion = 0;
        material->clouds.cutoff = .3F;
    } else if (layer >= 16) {
        material->sky.stars = {};
        auto& lens = layer == 19 ? material->clouds.dome : material->sky.dome;
        lens.radius = layer >= 18 ? .2F : .4F;
        if (layer == 16 || layer == 19) {
            lens.worldCenter = {0, -2, 5};
            lens.worldRadius = 4;
        }
        if (layer == 17) lens.worldRadius = 1; // outside the shell
        if (layer == 19) material->clouds.cirrus = 1;
    } else if (layer >= 12) {
        material->sky.stars = {};
        material->sky.filter = {.5F, 1, .25F};
        material->sky.saturation = .5F;
        material->sky.value = -.2F;
        if (layer == 13) {
            material->clouds.dome.radius = .3F;
            material->clouds.coverage = 2;
            material->clouds.cohesion = 0;
            material->clouds.filter = {.5F, .25F, 1};
        } else {
            material->sky.dome.radius = .4F;
        }
        if (layer == 14 || layer == 15) {
            material->fog.distances = {1, 2, 3, 5};
            material->fog.density = 1;
            material->fog.height = 2;
            material->fog.smoothness = 1;
            material->fog.colors.fill({.2F, .4F, .8F, 1});
            if (layer == 15) {
                material->sky.filter = {.25F, .125F, .375F};
                material->sky.saturation = 1.25F;
                material->sky.value = .25F;
                material->fog.colors.fill({2, 2, 2, 1});
            }
        }
    } else if (layer > 5) {
        material->sky.dome.radius = .4F;
        material->sky.starTiling = layer == 6 ? 1.F : 4.F;
        material->sky.stars = {.25F, 0, 0};
    }
    return material;
}
} // namespace azurerender::test
