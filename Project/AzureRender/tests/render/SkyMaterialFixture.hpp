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
    }
    return material;
}
} // namespace azurerender::test
