#pragma once
#include "assets/GltfLoader.hpp"
#include <stdexcept>

namespace azurerender {
inline void validateMaterialNormal(const AssetMaterial& material) {
    if (!material.normalXYDeadZone) return;
    const float threshold = *material.normalXYDeadZone;
    if (!material.normalTexturePresent || !(threshold >= 0.F && threshold < 1.F)) {
        throw std::invalid_argument("XY normal mapping requires a texture and a dead zone in [0, 1)");
    }
}
} // namespace azurerender
