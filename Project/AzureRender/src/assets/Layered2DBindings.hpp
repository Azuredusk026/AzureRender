#pragma once

#include "assets/Layered2DState.hpp"
#include <cstddef>

namespace azurerender {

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
