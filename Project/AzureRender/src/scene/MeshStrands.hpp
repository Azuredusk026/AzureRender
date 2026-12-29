#pragma once

#include <array>
#include <cstdint>

namespace azurerender::scene {

// One rigid node is a growth surface. Capacity, guide count, seed and map interpretation
// are load-time properties. Other properties come from the published scene each frame.
struct MeshStrands {
    static constexpr const char* kTypeId = "azure.mesh-strands";
    static constexpr std::uint32_t kVersion = 1;
    static constexpr unsigned maxRoots = 524288;
    static constexpr unsigned maxGuides = 8192;

    bool enabled = true;
    bool groomMap = false;
    std::uint32_t capacity = 65536;
    std::uint32_t guides = 640;
    std::uint32_t seed = 13;
    std::uint32_t segments = 4;
    float density = 1.F;
    float length = .072F;
    float diameter = .0028F;
    float clumping = .32F;
    float stiffness = .55F;
    std::array<float, 3> wind{.15F, .01F, 0.F};
    std::array<float, 3> brush{.5F, .5F, 0.F}; // Normalized viewport x, y, pressure.
    float brushRadius = .12F; // Fraction of viewport height.
    std::array<float, 3> tint{1.F, 1.F, 1.F};
    std::array<float, 3> tipTint{1.14F, 1.12F, 1.09F};
    float rootShade = .42F;
    float specular = .55F;
    float transmission = .65F;
    float roughness = .48F;
    std::uint32_t view = 0;
    float reveal = 1.F;

    bool sameGroom(const MeshStrands& b) const noexcept {
        return capacity == b.capacity && guides == b.guides && seed == b.seed && groomMap == b.groomMap;
    }
    bool operator==(const MeshStrands& b) const noexcept {
        return sameGroom(b) && enabled == b.enabled && segments == b.segments && density == b.density &&
               length == b.length && diameter == b.diameter && clumping == b.clumping && stiffness == b.stiffness &&
               wind == b.wind && brush == b.brush && brushRadius == b.brushRadius && tint == b.tint &&
               tipTint == b.tipTint && rootShade == b.rootShade && specular == b.specular &&
               transmission == b.transmission && roughness == b.roughness && view == b.view && reveal == b.reveal;
    }
};
} // namespace azurerender::scene
