#pragma once

#include "ecs/World.hpp"
#include "render/RenderSettings.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace azurerender::ecs {

struct PostProcessVolumeComponent {
    static constexpr const char* kTypeId = "azure.post-process";
    static constexpr std::uint32_t kVersion = 1;

    bool enabled = false;
    std::int32_t priority = 0;
    float exposureEv = 0.0F;
    float saturation = 1.0F;
    float contrast = 1.0F;
    std::array<float, 3> tint{1.0F, 1.0F, 1.0F};
    std::array<float, 3> lift{0.0F, 0.0F, 0.0F};
    std::array<float, 3> gamma{1.0F, 1.0F, 1.0F};
    bool bloomEnabled = true;
    float bloomThreshold = 1.05F;
    float bloomStrength = 0.16F;
    float vignetteStrength = 0.0F;
    float vignetteInner = 0.45F;
    float vignetteOuter = 1.15F;
};

inline std::uint16_t floatToHalfBits(float value) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint32_t sign = (bits >> 16U) & 0x8000U;
    std::int32_t exp = static_cast<std::int32_t>((bits >> 23U) & 0xFFU) - 127 + 15;
    std::uint32_t mant = bits & 0x007FFFFFU;
    if (exp <= 0) {
        if (exp < -10) return static_cast<std::uint16_t>(sign);
        mant = (mant | 0x00800000U) >> static_cast<std::uint32_t>(1 - exp);
        return static_cast<std::uint16_t>(sign | ((mant + 0x00001000U) >> 13U));
    }
    if (exp >= 31) {
        return static_cast<std::uint16_t>(sign | 0x7C00U);
    }
    return static_cast<std::uint16_t>(sign | (static_cast<std::uint32_t>(exp) << 10U) | ((mant + 0x00001000U) >> 13U));
}

inline std::uint32_t packHalf2x16(float low, float high) noexcept {
    return static_cast<std::uint32_t>(floatToHalfBits(low))
        | (static_cast<std::uint32_t>(floatToHalfBits(high)) << 16U);
}

inline std::uint32_t floatBitsToUint(float value) noexcept {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

inline bool applyActivePostProcessVolume(const World& world, RenderSettings& settings) noexcept {
    const auto* volumes = world.findComponentArray<PostProcessVolumeComponent>();
    if (volumes == nullptr) return false;
    const PostProcessVolumeComponent* selected = nullptr;
    Entity selectedEntity = kInvalidEntity;
    const auto& entities = volumes->entities();
    const auto& dense = volumes->dense();
    for (std::size_t i = 0; i < dense.size(); ++i) {
        const Entity entity = entities[i];
        if (!world.valid(entity)) continue;
        const auto& volume = dense[i];
        if (!volume.enabled) continue;
        if (selected == nullptr
            || volume.priority > selected->priority
            || (volume.priority == selected->priority && entity < selectedEntity)) {
            selected = &volume;
            selectedEntity = entity;
        }
    }
    if (selected == nullptr) return false;
    auto clampFinite = [](float v, float lo, float hi, float fallback) {
        return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    settings.grade.exposureEv = clampFinite(selected->exposureEv, -8.0F, 8.0F, settings.grade.exposureEv);
    settings.grade.saturation = clampFinite(selected->saturation, 0.0F, 2.0F, settings.grade.saturation);
    settings.grade.contrast = clampFinite(selected->contrast, 0.0F, 2.0F, settings.grade.contrast);
    for (std::size_t c = 0; c < 3; ++c) {
        settings.grade.tint[c] = clampFinite(selected->tint[c], 0.0F, 2.0F, settings.grade.tint[c]);
        settings.grade.lift[c] = clampFinite(selected->lift[c], -1.0F, 1.0F, settings.grade.lift[c]);
        settings.grade.gamma[c] = clampFinite(selected->gamma[c], 0.2F, 4.0F, settings.grade.gamma[c]);
    }
    settings.grade.vignetteStrength = clampFinite(selected->vignetteStrength, 0.0F, 1.0F, settings.grade.vignetteStrength);
    settings.grade.vignetteInner = clampFinite(selected->vignetteInner, 0.0F, 2.0F, settings.grade.vignetteInner);
    settings.grade.vignetteOuter = clampFinite(selected->vignetteOuter, 0.05F, 3.0F, settings.grade.vignetteOuter);
    settings.bloom.enabled = selected->bloomEnabled;
    settings.bloom.threshold = clampFinite(selected->bloomThreshold, 0.0F, 8.0F, settings.bloom.threshold);
    settings.bloom.strength = clampFinite(selected->bloomStrength, 0.0F, 2.0F, settings.bloom.strength);
    return true;
}

}  // namespace azurerender::ecs
