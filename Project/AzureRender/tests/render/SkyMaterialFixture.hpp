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
    } else if (layer > 5) {
        material->sky.dome.radius = .4F;
        material->sky.starTiling = layer == 6 ? 1.F : 4.F;
        material->sky.stars = {.25F, 0, 0};
    }
    return material;
}
} // namespace azurerender::test
