#pragma once
#include "render/local_shadows/PointShadow.hpp"
#include <cstring>

namespace azurerender::test {
using PointQuery = std::array<float, 4>;

// Compact two-page atlas. The page to the left, unused rows and face
// borders stay clear. Each face has a blocker at depth .97 with a small
// off-centre opening. A PCF footprint that crosses a face will leak light.
inline ObjectShadowGpuRecord pointQueries(unsigned& width, unsigned& height, std::vector<char>& pixels,
                                          std::vector<PointQuery>& queries, std::vector<PointQuery>& expected) {
    using namespace local_shadows;
    width = 2 * kObjectShadowTileSize;
    height = kObjectShadowTileSize;
    std::vector<std::uint16_t> atlas(width * height, 65535);
    RenderLight light{};
    light.shape.type = LightKind::Point;
    light.position[0] = .5F;
    light.position[1] = -.75F;
    light.position[2] = 1.F;
    light.radius = 8.F;
    ecs::ObjectShadowComponent cfg;
    cfg.normalBias = cfg.lightBias = 0.F;
    cfg.filterRadiusX = cfg.filterRadiusY = 4.F;
    auto page = pointProjection(light, cfg, 1);
    page.gpu.atlasRect = {.5F, 0, .5F, 1};
    queries.clear();
    expected.clear();
    for (unsigned face = 0; face < pointFaces; ++face) {
        const unsigned left = kObjectShadowTileSize + (face % pointColumns) * pointFaceSize;
        const unsigned top = (face / pointColumns) * pointFaceSize;
        for (unsigned y = 1; y + 1 < pointFaceSize; ++y)
            for (unsigned x = 1; x + 1 < pointFaceSize; ++x) {
                if (x > 210 && x < 280 && y > 210 && y < 280) continue;
                atlas[(top + y) * width + left + x] = 63569;
            }
        const auto add = [&](float x, float y, float distance, float lit) {
            const auto& basis = pointBasis[face];
            PointQuery pos{};
            for (unsigned i = 0; i < 3; ++i)
                pos[i] = page.gpu.receiverSampling[i] + basis.right[i] * x + basis.up[i] * y +
                         basis.forward[i] * distance;
            queries.insert(queries.end(), {pos, {0, 0, 1, 0}, {}});
            expected.push_back({lit, float(face), x, y});
        };
        add(0, 0, 1, 1);
        add(0, 0, 3, 0);
        add(1.5F, 1.125F, 3, 1);
        add(-1.5F, 1.125F, 3, 0);
        add(1.5F, -1.125F, 3, 0);
        add(0, 0, .03125F, 1);
        add(0, 0, 8.5F, 1);
        // Approach every shared edge and corner from each adjacent face.
        constexpr float edge = 3.F - 1.F / 4096.F;
        for (float s : {-edge, edge}) {
            add(s, 0, 3, 0);
            add(0, s, 3, 0);
            add(s, edge, 3, 0);
            add(s, -edge, 3, 0);
        }
    }
    pixels.resize(atlas.size() * sizeof(std::uint16_t));
    std::memcpy(pixels.data(), atlas.data(), pixels.size());
    return page.gpu;
}
} // namespace azurerender::test
