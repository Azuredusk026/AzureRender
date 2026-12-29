#pragma once

#include "render/features/FeatureIndexRange.hpp"
#include "render/features/granular/SurfaceEvolution.hpp"

#include <bitset>
#include <cstddef>
#include <cstdint>

namespace azurerender::granular {

// Each index is a lattice point relative to an integer instance origin.
constexpr int tileUnits = 32;
constexpr int outerRadius = 104;
constexpr int localRadius = windowRadius + 2;
constexpr int localSide = 2 * localRadius;
constexpr auto localTiles = localSide * localSide;
constexpr unsigned coordinateBits = 13;
constexpr unsigned coordinateMask = (1U << coordinateBits) - 1U;
constexpr int encodedOrigin = outerRadius * tileUnits;
static_assert(2 * encodedOrigin <= coordinateMask && 2 * coordinateBits < 32);
constexpr int coarseStep = tileUnits / 2;
constexpr int outerBlock = 4;
static_assert(outerRadius % outerBlock == 0 && localRadius % outerBlock == 0);
constexpr unsigned outerInstances = (4 * outerRadius * outerRadius - localTiles) / (outerBlock * outerBlock);
constexpr unsigned fineStart = 1 + outerInstances; // instance 0 draws unoffset transition cells
constexpr unsigned maxInstances = fineStart + localTiles;
constexpr unsigned blockIndices = outerBlock * outerBlock * 2 * 2 * 6;
constexpr unsigned fineIndices = tileUnits * tileUnits * 6;
constexpr unsigned fixedIndices = blockIndices + fineIndices;
// Each of a tile's four coarse cells has at most two subdivided edges.
constexpr unsigned maxIndices = fixedIndices + localTiles * 4 * (2 * coarseStep + 2) * 3;
using GridDraws = std::array<FeatureIndexRange, 3>;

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

void writeTemplates(std::uint32_t* indices, Tile* origins);
GridDraws writeLocalGrid(std::uint32_t* indices, Tile* origins, const Refinement& tiles);
} // namespace azurerender::granular
