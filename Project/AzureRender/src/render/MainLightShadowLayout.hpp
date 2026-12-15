#pragma once
#include <cstdint>
#include <stdexcept>

namespace azurerender {
// The receiver addresses a 2x2 grid. Medium uses the first row only.
struct MainLightShadowLayout {
    static constexpr const char* key = "render.mainLightShadowQuality";
    std::uint32_t quality = 2;
    std::uint32_t atlasSize = 4096;
    std::uint32_t configuredCascades = 4;

    static constexpr MainLightShadowLayout resolve(std::uint32_t level) {
        switch (level) {
        case 0: return {0, 0, 1};
        case 1: return {1, 2048, 2};
        case 2: return {};
        default: throw std::invalid_argument("Unknown main light shadow quality");
        }
    }
    constexpr bool enabled() const { return atlasSize != 0; }
    constexpr std::uint32_t activeCascades() const { return enabled() ? configuredCascades : 0; }
    constexpr std::uint32_t tileSize() const { return atlasSize / 2; }
    // A cleared depth binding keeps object-shadow records and the bounds pass valid.
    constexpr std::uint32_t storageSize() const { return enabled() ? atlasSize : 16; }
};
} // namespace azurerender
