#pragma once
#include "foundation/SettingRegistry.hpp"
#include "render/MainLightShadowLayout.hpp"
#include <optional>

namespace azurerender {
inline void registerMainLightShadowQuality(SettingRegistry& registry) {
    registry.add({MainLightShadowLayout::key, "Main light shadows: disabled, medium or high",
                  2, 0., 2., false, true, true});
    registry.add({MainLightShadowLayout::filterKey,
                  "Main light filtering: contact hardening, nearest, bilinear, tent 3, 5 or 7",
                  0, 0., 5., false, true, true});
}

inline MainLightShadowLayout mainLightShadowLayout(const SettingRegistry& registry) {
    return MainLightShadowLayout::resolve(registry.get(MainLightShadowLayout::key).get<std::uint32_t>(),
                                          registry.get(MainLightShadowLayout::filterKey).get<std::uint32_t>());
}

// Upper bounds per visibility evaluation, before cascade blending. A receiver can
// leave the shadow volume or skip sampling, so this is not a GPU activity counter.
inline nlohmann::json mainLightShadowFilterReport(MainLightShadowLayout layout,
                                                  std::optional<MainLightShadowFilter> filter = {}) {
    if (filter) layout.filter = *filter;
    const auto id = static_cast<std::uint32_t>(layout.filter);
    const char* mode = "disabled";
    nlohmann::json comparisons = 0;
    if (layout.enabled()) {
        switch (layout.filter) {
        case MainLightShadowFilter::ContactHardening: mode = "contact-hardening"; comparisons = nullptr; break;
        case MainLightShadowFilter::Nearest: mode = "nearest"; comparisons = 1; break;
        case MainLightShadowFilter::Bilinear: mode = "bilinear"; comparisons = 4; break;
        case MainLightShadowFilter::Tent3: mode = "tent-3"; comparisons = 16; break;
        case MainLightShadowFilter::Tent5: mode = "tent-5"; comparisons = 36; break;
        case MainLightShadowFilter::Tent7: mode = "tent-7"; comparisons = 64; break;
        }
    }
    return {{"requested", id}, {"mode", mode}, {"fixedComparisonsPerCascade", comparisons}};
}

inline nlohmann::json mainLightShadowReport(const MainLightShadowLayout& layout) {
    return {{"quality", layout.quality},
            {"enabled", layout.enabled()},
            {"atlasSize", layout.atlasSize},
            {"storageSize", layout.storageSize()},
            {"tileSize", layout.tileSize()},
            {"configuredCascades", layout.configuredCascades},
            {"activeCascades", layout.activeCascades()}};
}
} // namespace azurerender
