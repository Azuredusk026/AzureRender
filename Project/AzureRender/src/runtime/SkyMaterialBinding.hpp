#pragma once
#include "runtime/AssetDatabase.hpp"
#include "render/sky/SkySettings.hpp"
#include "render/sky/SkyMaterial.hpp"

namespace azurerender {
inline void setSkyImages(SkySettings& sky, std::shared_ptr<const SkyImages> images) {
    if (!sky.material || !images || sky.material->images->assets != images->assets ||
        sky.material->images->authoredMips != images->authoredMips ||
        sky.material->images->nearestMip != images->nearestMip ||
        sky.material->images->srgb != images->srgb || sky.material->images->maxDimension != images->maxDimension)
        throw std::invalid_argument("Lighting variants must use the same sky images");
    auto resolved = std::make_shared<SkyMaterial>(*sky.material);
    resolved->images = std::move(images);
    sky.material = std::move(resolved);
}

inline void resolveSkyImages(SkySettings& sky, const AssetDatabase& assets) {
    if (!sky.material) return;
    auto images = std::make_shared<SkyImages>(*sky.material->images);
    images->fingerprint = "skyImages:" + std::to_string(images->maxDimension) + "|";
    for (std::size_t i = 0; i < images->assets.size(); ++i) {
        if (images->assets[i].empty()) continue;
        auto& file = images->files[i];
        file = assets.resolveReference(images->assets[i]);
        const auto revision = assets.fingerprintForResolvedPath(file).value_or(assets.version());
        if (images->authoredMips[i]) images->fingerprint += "authored:";
        if (images->nearestMip[i]) images->fingerprint += "nearest:";
        images->fingerprint += std::string(SkyImages::names[i]) + (images->srgb[i] ? "=s:" : "=l:") +
                               file.generic_u8string() + ":" + std::to_string(revision) + "|";
    }
    setSkyImages(sky, std::move(images));
}
} // namespace azurerender
