#pragma once

#include "render/RenderQuality.hpp"
#include "runtime/ProjectSaveStore.hpp"

namespace azurerender {

// A script can request a resource preset for the next launch. Only the typed
// selector enters the user layer. Individual render keys stay private to the host.
[[nodiscard]] inline bool applyPlayerQualityPreference(SettingRegistry& registry,
                                                       const ProjectSaveStore& profile) {
    const auto payload = profile.read("render-quality");
    if (!payload.is_array() || payload.size() != 2 || !payload[0].is_number_integer() ||
        payload[0] != 1 || !payload[1].is_number_integer()) return false;

    if (payload[1].is_number_unsigned() && payload[1].get<std::uint64_t>() > 2) return false;
    for (int tier = -1; tier <= 2; ++tier) {
        if (payload[1] == tier)
            return registry.set(kRenderQualityTier, tier, SettingSource::UserFile).passed;
    }
    return false;
}

} // namespace azurerender
