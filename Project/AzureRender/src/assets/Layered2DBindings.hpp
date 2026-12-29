#pragma once

#include "assets/Layered2DState.hpp"
#include <cstddef>

namespace azurerender {

// Parser, authoring preflight and renderer must agree before a structural
// change can be published. Each base layer and each variant occupies a slot.
inline constexpr std::size_t layeredItemLimit = 256;
inline constexpr std::size_t layeredBindingLimit = 512;

inline std::size_t layeredBindingCount(const Layered2DScene& scene) noexcept {
    std::size_t count = scene.items.size();
    for (const auto& item : scene.items) count += item.variants.size();
    return count;
}

// Equal resource layout within the same asset. Ordering matters because the
// renderer assigns a contiguous descriptor range to each layer and its variants.
inline bool sameLayeredBindings(const Layered2DScene& a, const Layered2DScene& b) noexcept {
    if (a.ui != b.ui || a.size != b.size || a.rules != b.rules ||
        a.items.size() != b.items.size() || a.particles.size() != b.particles.size())
        return false;
    for (std::size_t i = 0; i < a.items.size(); ++i) {
        const auto& from = a.items[i];
        const auto& to = b.items[i];
        if (from.id != to.id || from.image != to.image || from.normal != to.normal ||
            from.mask != to.mask || from.variants != to.variants)
            return false;
    }
    for (std::size_t i = 0; i < a.particles.size(); ++i) {
        const auto& from = a.particles[i];
        const auto& to = b.particles[i];
        if (from.id != to.id || from.count != to.count) return false;
    }
    return true;
}
} // namespace azurerender
