#pragma once
#include "foundation/SettingRegistry.hpp"
#include "render/MainLightShadowLayout.hpp"

namespace azurerender {
inline void registerMainLightShadowQuality(SettingRegistry& registry) {
    registry.add({MainLightShadowLayout::key, "Main light shadows: disabled, medium or high",
                  2, 0., 2., false, true, true});
}

inline MainLightShadowLayout mainLightShadowLayout(const SettingRegistry& registry) {
    return MainLightShadowLayout::resolve(registry.get(MainLightShadowLayout::key).get<std::uint32_t>());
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
