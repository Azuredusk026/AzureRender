#pragma once
#include "foundation/SettingRegistry.hpp"
#include "render/MainLightShadowLayout.hpp"
#include <cstdint>
#include <string>

namespace azurerender {

inline constexpr const char* kRenderQualityTier = "render.qualityTier";

inline std::uint32_t skyDetailTier(const SettingRegistry& registry) {
    const int tier = registry.get(kRenderQualityTier).get<int>();
    return tier < 0 ? 2U : static_cast<std::uint32_t>(tier);
}

// Select the startup resource policy independently of the viewport scale,
// frame pacing, presentation and authored lighting. Mode 1 filters edges
// without allocating any multisample attachments.
inline void registerRenderQuality(SettingRegistry& registry) {
    const auto tier = [](int mode, int samples, int shadow) -> SettingRegistry::Json {
        return {{"render.antiAliasing", mode}, {"render.msaaSamples", samples},
                {"render.msaaSharedLighting", false}, {"render.compactObjectShadows", shadow < 2},
                {"render.reuseMsaaAttachments", false},
                {"render.multisampleStencil", true}, {MainLightShadowLayout::key, shadow},
                {MainLightShadowLayout::filterKey, 0}};
    };
    registry.addPreset(kRenderQualityTier,
        "Render quality: authored (-1), low (0), balanced (1), high (2)",
        {tier(1, 2, 0), tier(4, 2, 1), tier(4, 4, 2)});
}

inline SettingRegistry::Json renderQualityReport(const SettingRegistry& registry,
    std::uint32_t mode, std::uint32_t samples, std::uint64_t allocatedBytes, const std::string& fallback,
    bool sharedLightingAvailable = true) {
    using Json = SettingRegistry::Json;
    const auto settings = registry.describe("render.");
    Json fields = Json::object();
    for (const auto& item : settings.items()) {
        const auto& setting = item.value();
        if (setting.value("preset", "") != kRenderQualityTier) continue;
        fields[item.key()] = {{"value", setting.at("value")}, {"source", setting.at("source")},
                              {"inherited", setting.at("inherited")}};
    }
    const bool requested = registry.get("render.msaaSharedLighting").get<bool>();
    const auto reason = !requested ? "disabled" : !sharedLightingAvailable ? "catalog-limit"
        : mode != 4 || (samples != 2 && samples != 4) ? "no-multisampling" : "";
    return {{"tier", registry.get(kRenderQualityTier)}, {"skyDetailTier", skyDetailTier(registry)},
            {"sharedLighting", {{"requested", requested}, {"available", sharedLightingAvailable},
                                {"eligible", *reason == '\0'}, {"reason", reason}}},
            {"source", settingSourceName(registry.source(kRenderQualityTier))},
            {"settings", std::move(fields)}, {"antiAliasing", mode},
            {"requestedSamples", mode == 4 ? registry.get("render.msaaSamples") : Json(1)},
            {"actualSamples", samples}, {"mainMultisampleAllocatedBytes", allocatedBytes},
            {"fallback", fallback}};
}

} // namespace azurerender
