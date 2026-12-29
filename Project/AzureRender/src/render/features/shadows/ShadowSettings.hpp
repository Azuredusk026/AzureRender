#pragma once

#include "render/CascadedShadow.hpp"
#include "render/MainLightShadowLayout.hpp"
#include "render/features/FeatureValue.hpp"
#include <optional>

namespace azurerender {
struct ShadowSettings {
    static constexpr std::uint32_t kSchemaVersion = 1;

    // Maximum PCSS penumbra radius measured in shadow-map texels.
    float maximumFilterRadiusTexels = 8.0F;
    ShadowCascadeFractions cascadeFractions;

    // Empty inherits the selected device profile. Only sampling can change
    // per camera; attachment size and cascade count remain device choices.
    std::optional<MainLightShadowFilter> filter;

    MainLightShadowFilter resolve(MainLightShadowFilter fallback) const noexcept {
        return filter.value_or(fallback);
    }
    void validate(float nearPlane, float distance) const {
        cascadeFractions.validate(nearPlane, distance);
        feature::requireRange(maximumFilterRadiusTexels, 1.F, 16.F, "shadow.maximumFilterRadiusTexels");
        if (filter && *filter > MainLightShadowFilter::Tent7) throw std::invalid_argument("Invalid shadowFilter");
    }
};
} // namespace azurerender
