#pragma once

#include "render/features/granular/SurfaceEvolution.hpp"

#include <vector>

struct LoadedAsset;
namespace azurerender::granular {
struct HeightGrid {
    Vec4 chart{}; // world minimum XZ, samples per metre, side
    std::vector<Vec4> samples; // Y, dY/dX, dY/dZ, crest curvature
};

// Source is the same rigid grid consumed by the collision mesh resolver.
// Vertex order is immaterial. A null mesh denotes the horizontal plane.
HeightGrid readHeightGrid(const LoadedAsset* mesh);
} // namespace azurerender::granular
