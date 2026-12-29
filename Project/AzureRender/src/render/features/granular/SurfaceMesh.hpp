#pragma once

#include "render/features/granular/SurfaceEvolution.hpp"

#include <bitset>
#include <cstddef>
#include <cstdint>

namespace azurerender::granular {

// Each index directly encodes a lattice point. The unchanged outer region
// lives at the beginning of each frame slot's index buffer.
constexpr int tileUnits = 32;
constexpr int outerRadius = 104;
constexpr int localRadius = windowRadius + 2;
constexpr int localSide = 2 * localRadius;
constexpr auto localTiles = localSide * localSide;
constexpr unsigned coordinateBits = 13;
constexpr unsigned coordinateMask = (1U << coordinateBits) - 1U;
constexpr int encodedOrigin = outerRadius * tileUnits;
static_assert(2 * encodedOrigin <= coordinateMask && 2 * coordinateBits < 32);
constexpr std::size_t coarseIndices = (4 * outerRadius * outerRadius - localTiles) * 2 * 2 * 6;
constexpr std::size_t maxIndices = coarseIndices + localTiles * tileUnits * tileUnits * 6;

struct Refinement {
    std::bitset<localTiles> mask;
    bool active(int x, int z) const;
};

class Activity {
public:
    Refinement update(const Evolution& step);
    void clear() { expires_.fill(0); }
private:
    // Absolute expiry per metre. Copying a candidate needs no heap
    // allocations, even when a wave has touched the entire window.
    void relocate(Tile center);
    Tile center_{};
    std::array<std::int64_t, localTiles> expires_{};
};

void writeOuterGrid(std::uint32_t* output);
std::size_t writeLocalGrid(std::uint32_t* output, const Refinement& tiles);
} // namespace azurerender::granular
