#pragma once

#include "assets/GltfLoader.hpp"
#include "assets/StylizedToon.hpp"
#include <cstdint>
#include <optional>

namespace azurerender {

// The origin follows a node in this mesh, including its evaluated animation pose.
// NPR radial lighting and stylized probes are mutually exclusive material paths.
inline std::optional<std::uint32_t> materialOriginNode(const AssetMaterial& material) {
    if (material.stylizedToon) return material.stylizedToon->probeAnchor;
    if (material.nprDiffuse.rimOrigin.present) return material.nprDiffuse.rimOrigin.node;
    return std::nullopt;
}

// The same immutable surface profile may be shared by different mesh slots.
inline void bindProbeAnchor(AssetMaterial& material, std::uint32_t node) {
    auto local = std::make_shared<StylizedToon>(*material.stylizedToon);
    local->probeAnchor = node;
    material.stylizedToon = std::move(local);
}

} // namespace azurerender
