#pragma once
#include <cstdint>
#include <stdexcept>

namespace azurerender {
// The light atlas layout and its visibility kernel are independent startup choices.
enum class MainLightShadowFilter : std::uint32_t {
    ContactHardening = 0,
    Nearest = 1,
    Bilinear = 2,
    Tent3 = 3,
    Tent5 = 4,
    Tent7 = 5
};

constexpr bool mainShadowNeedsTileBounds(MainLightShadowFilter filter) {
    // Only the variable-size blocker search consumes the conservative min/max grid.
    return filter == MainLightShadowFilter::ContactHardening;
}

constexpr float mainShadowKernelParameter(MainLightShadowFilter filter, float maximumRadius) {
    // The shared GPU slot holds the existing positive radius or a negative kernel id.
    return filter == MainLightShadowFilter::ContactHardening
               ? maximumRadius : -static_cast<float>(filter);
}

// The receiver addresses a 2x2 grid. Medium uses the first row only.
struct MainLightShadowLayout {
    static constexpr const char* key = "render.mainLightShadowQuality";
    static constexpr const char* filterKey = "render.mainLightShadowFilter";
    std::uint32_t quality = 2;
    std::uint32_t atlasSize = 4096;
    std::uint32_t configuredCascades = 4;
    MainLightShadowFilter filter = MainLightShadowFilter::ContactHardening;

    static constexpr MainLightShadowLayout resolve(std::uint32_t level, std::uint32_t kernel = 0) {
        if (kernel > static_cast<std::uint32_t>(MainLightShadowFilter::Tent7))
            throw std::invalid_argument("Unknown main light shadow filter");
        const auto filter = static_cast<MainLightShadowFilter>(kernel);
        switch (level) {
        case 0: return {0, 0, 1, filter};
        case 1: return {1, 2048, 2, filter};
        case 2: return {2, 4096, 4, filter};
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
