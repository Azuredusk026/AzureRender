#pragma once

#include "assets/GltfLoader.hpp"
#include <array>
#include <cmath>
#include <stdexcept>

namespace azurerender {

// Generic scene refraction and hair are mutually exclusive. The per-class
// view parameter slot is CPU-only for glass. Leave the fragment ABI unchanged.
struct RefractionOscillation {
    float u{}, v{}, angularSpeed{};

    void store(AssetMaterial& material) const {
        if (material.materialClass != AssetMaterialClass::Generic ||
            !(material.materialFeatures & MaterialFeatureSceneRefraction) ||
            !std::isfinite(u) || !std::isfinite(v) || !std::isfinite(angularSpeed) ||
            std::abs(u) > 1.F || std::abs(v) > 1.F || std::abs(angularSpeed) > 1024.F)
            throw std::invalid_argument("Invalid scene refraction oscillation");
        material.hairViewParameters = {u, v, angularSpeed, 1.F};
    }

    static RefractionOscillation from(const AssetMaterial& material) noexcept {
        if (!(material.materialFeatures & MaterialFeatureSceneRefraction) ||
            material.materialClass != AssetMaterialClass::Generic || material.hairParameters[3] < 1.F)
            return {};
        const auto& p = material.hairViewParameters;
        return {p[0], p[1], p[2]};
    }

    void apply(std::array<float, 4>& uv, double seconds) const noexcept {
        const float phase = static_cast<float>(std::sin(seconds * angularSpeed));
        uv[2] += u * phase;
        uv[3] += v * phase;
    }
};
} // namespace azurerender
