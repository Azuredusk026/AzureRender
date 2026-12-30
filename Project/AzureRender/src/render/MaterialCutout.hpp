#pragma once

#include "assets/EnvironmentUnlit.hpp"
#include "assets/GltfLoader.hpp"

namespace azurerender {
// Two low bits are shared by the material push and motion flags. Existing
// modes retain their glTF values. Dithered draws are still MASK on the CPU.
struct MaterialCutout {
    static constexpr std::uint32_t kBayer4 = 3;
    float parameter;
    std::uint32_t mode;

    static MaterialCutout of(const AssetMaterial& m) noexcept {
        if (m.alphaMode == AssetAlphaMode::Mask && m.environmentUnlit && m.environmentUnlit->ditherFade)
            return {*m.environmentUnlit->ditherFade, kBayer4};
        return {m.alphaCutoff, static_cast<std::uint32_t>(m.alphaMode)};
    }
};
} // namespace azurerender
