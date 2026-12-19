#pragma once

#include <array>
#include <cstdint>

namespace azurerender::scene {

// The grid is world-aligned. Its owning node places the first probe.
struct IndirectLightGrid {
    static constexpr const char* kTypeId="azure.indirect-light-grid";
    static constexpr std::uint32_t kVersion=1;
    bool enabled=false;
    float spacing=1.F, intensity=1.F, responseSeconds=.08F;
    std::uint32_t sizeX=8, sizeY=4, sizeZ=8, bounces=1;
};

// Local X and Y are the two patch axes. Face normal is their cross product.
struct DiffuseReflector {
    static constexpr const char* kTypeId="azure.diffuse-reflector";
    static constexpr std::uint32_t kVersion=1;
    bool enabled=true;
    float width=1.F, height=1.F;
    std::array<float,3> albedo{.5F,.5F,.5F};
    std::array<float,3> emission{};
};

// A soft spherical blocker driven by the current node transform.
struct IndirectLightBlocker {
    static constexpr const char* kTypeId="azure.indirect-light-blocker";
    static constexpr std::uint32_t kVersion=1;
    bool enabled=true;
    std::array<float,3> offset{};
    float radius=.5F, opacity=1.F;
};

} // namespace azurerender::scene
