#pragma once

#include "assets/image/ImageCodec.hpp"
#include "render/SampledTextureCache.hpp"
#include "render/sky/SkyMaterial.hpp"
#include <utility>

namespace azurerender {
struct SkyImageUpload {
    SampledTextureUpload info;
    std::vector<std::uint8_t> pixels;
};

// Retain whole authored levels, including partial chains. A size limit
// selects the first fitting level but never changes the stored samples.
inline SkyImageUpload prepareSkyImage(DecodedImage image, const SkyImages& maps, std::size_t slot) {
    const auto limit = maps.maxDimension;
    if (!image.width || !image.height || !limit) throw std::invalid_argument("Empty sky map or limit");
    SkyImageUpload upload;
    auto& info = upload.info;
    info.width = image.width;
    info.height = image.height;
    info.sampler.mipmapLinear = !maps.nearestMip.at(slot);
    if (maps.srgb[slot]) {
        info.format = VK_FORMAT_R8G8B8A8_SRGB;
        info.semantic = TextureFilterSemantic::Srgb;
    }
    if (SkyImages::isCoordinateMap(slot)) {
        if (image.sourceChannels != 4 || image.precision != ImagePrecision::UInt8 ||
            std::max(image.width, image.height) > limit)
            throw std::invalid_argument("Expected RGBA8 dome coordinates within maxDimension");
        info.mipLevels = 1;
        info.sampler.addressU = info.sampler.addressV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
    auto& pixels = upload.pixels;
    if (maps.authoredMips[slot]) {
        auto w = image.width, h = image.height;
        for (auto& level : image.mipLevels) {
            if (!w || w != level.width || h != level.height ||
                level.rgba8.size() % 4 || level.rgba8.size() / 4 != std::uint64_t(w) * h)
                throw std::invalid_argument("Invalid sky mip sequence");
            if (std::max(w, h) <= limit) {
                if (!info.mipLevels) {
                    info.width = w;
                    info.height = h;
                    pixels = std::move(level.rgba8);
                } else {
                    pixels.insert(pixels.end(), level.rgba8.begin(), level.rgba8.end());
                }
                ++info.mipLevels;
            }
            w = (w == 1 && h == 1) ? 0u : std::max(1u, w / 2);
            h = std::max(1u, h / 2);
        }
        if (!info.mipLevels) throw std::invalid_argument("Missing authored sky mip within maxDimension");
        return upload;
    }
    pixels = convertImageToRgba8(std::move(image), false).pixels;
    if (std::max(info.width, info.height) > limit) {
        const auto chain = buildTextureMipChain(pixels, info.width, info.height, info.semantic);
        std::size_t start = 0;
        info.mipLevels = chain.levels;
        while (std::max(info.width, info.height) > limit) {
            start += std::size_t(info.width) * info.height * 4;
            info.width = std::max(info.width / 2, 1u);
            info.height = std::max(info.height / 2, 1u);
            --info.mipLevels;
        }
        pixels.assign(chain.pixels.begin() + start, chain.pixels.end());
    }
    return upload;
}
} // namespace azurerender
