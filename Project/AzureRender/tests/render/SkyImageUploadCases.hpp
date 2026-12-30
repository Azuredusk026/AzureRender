#pragma once
#include "render/sky/SkyImageUpload.hpp"
#include "../support/Check.hpp"

namespace azurerender::test {
inline void checkSkyImageUpload(rhi::IGpuAllocator& allocator, rhi::IRhi& backend) {
    DecodedImage image;
    image.width = 131;
    image.height = 67;
    image.sourceChannels = 4;
    for (unsigned n = 0; n < 4; ++n) {
        const auto w = image.width >> n, h = image.height >> n;
        image.mipLevels.push_back({w, h, std::vector<std::uint8_t>(w * h * 4, std::uint8_t(n * 50))});
    }
    image.rgba8 = image.mipLevels.front().rgba8;
    SkyImages maps;
    maps.assets[0] = "intensity";
    maps.maxDimension = 64;
    maps.srgb[0] = true;
    const auto generated = prepareSkyImage(image, maps, 0);
    AZURE_TEST_CHECK(generated.info.width == 32 && generated.info.height == 16 &&
                     generated.info.mipLevels == 6 && generated.info.sampler.mipmapLinear);
    AZURE_TEST_CHECK(std::all_of(generated.pixels.begin(), generated.pixels.end(), [](auto v) { return v == 0; }));

    maps.authoredMips[0] = maps.nearestMip[0] = true;
    const auto stored = prepareSkyImage(image, maps, 0);
    AZURE_TEST_CHECK(stored.info.width == 32 && stored.info.height == 16 && stored.info.mipLevels == 2);
    AZURE_TEST_CHECK(stored.info.format == VK_FORMAT_R8G8B8A8_SRGB && !stored.info.sampler.mipmapLinear);
    auto expected = image.mipLevels[2].rgba8;
    const auto& tail = image.mipLevels[3].rgba8;
    expected.insert(expected.end(), tail.begin(), tail.end());
    AZURE_TEST_CHECK(stored.pixels == expected);

    auto reject = [&](DecodedImage broken) {
        try {
            (void)prepareSkyImage(std::move(broken), maps, 0);
        } catch (const std::invalid_argument&) {
            return;
        }
        throw std::runtime_error("Accepted malformed or missing authored sky mip");
    };
    auto broken = image;
    broken.mipLevels[2].rgba8.pop_back();
    reject(broken);
    broken = image;
    ++broken.mipLevels.back().width;
    reject(broken);
    broken.mipLevels.resize(2);
    reject(broken);
    broken.mipLevels.clear();
    reject(broken);

    SampledTextureCache cache(allocator, backend);
    const auto point = cache.acquire(stored.pixels, stored.info);
    maps.nearestMip[0] = false;
    const auto linear = prepareSkyImage(image, maps, 0);
    const auto smooth = cache.acquire(linear.pixels, linear.info);
    const auto again = cache.acquire(stored.pixels, stored.info);
    AZURE_TEST_CHECK(point.sampler && smooth.sampler && point.sampler != smooth.sampler);
    AZURE_TEST_CHECK(point.view == again.view && point.sampler == again.sampler);
    AZURE_TEST_CHECK(cache.statistics().uniqueTextures == 2 && cache.statistics().hits == 1);
}
} // namespace azurerender::test
