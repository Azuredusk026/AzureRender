#pragma once

#include <cstdint>

namespace azurerender {
// Indices into this graph's declaration arrays, never Vulkan object handles.
// Optional outputs are absent until the owning view supplies them.
struct UniversalResourceData {
    std::uint32_t color = UINT32_MAX;
    std::uint32_t depth = UINT32_MAX;
    std::uint32_t normal = UINT32_MAX;
    std::uint32_t shadow = UINT32_MAX;
    std::uint32_t motion = UINT32_MAX;
    std::uint32_t motionSurfaceDepth = UINT32_MAX;
    std::uint32_t displayMask = UINT32_MAX;
};

using SceneGraphResources = UniversalResourceData;
} // namespace azurerender
