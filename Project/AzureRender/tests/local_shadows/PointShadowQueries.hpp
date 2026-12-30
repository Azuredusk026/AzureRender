#pragma once
#include "render/local_shadows/SpotShadow.hpp"
#include <cmath>
#include <cstring>

namespace azurerender::test {
using PointQuery = std::array<float, 4>;

// The left page holds a spot projection. The unused rows and borders
// stay clear. Each cube face has a blocker at depth .97 with a small
// off-centre opening. A PCF footprint that crosses a face will leak light.
inline ObjectShadowGpuRecord pointQueries(unsigned& width, unsigned& height, std::vector<char>& pixels,
                                          std::vector<PointQuery>& queries, std::vector<PointQuery>& expected,
                                          ObjectShadowGpuRecord& spotRecord) {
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
    const auto tilted = [&](unsigned left, unsigned top, unsigned face, const FaceBasis& basis, unsigned extent,
                            float scale, float depthA, float depthB) {
        // Intersect texel-centre rays with .6x - .25y + z = 1.5
        // independently of the receiver implementation. Fractional samples
        // on the plane must be lit. Samples behind the plane must stay dark.
        const float focal = .5F * float(extent) * scale;
        const auto ray = [=](float texel) { return (texel - .5F * float(extent)) / focal; };
        const auto intersection = [](float u, float v) { return 1.5F / (1.F + .6F * u - .25F * v); };
        for (unsigned y = 50; y <= 70; ++y)
            for (unsigned x = 50; x <= 70; ++x) {
                const float w = intersection(ray(x + .5F), ray(y + .5F));
                const float z = depthA + depthB / w;
                atlas[(top + y) * width + left + x] = static_cast<std::uint16_t>(std::round(65535.F * z));
            }
        const bool isSpot = face == pointFaces;
        for (float delta : {0.F, .25F}) {
            const float u = ray(60.125F), v = ray(60.875F), w = intersection(u, v) + delta;
            PointQuery sample{}, normal{};
            for (unsigned i = 0; i < 3; ++i) {
                sample[i] = page.gpu.receiverSampling[i] +
                            (basis.right[i] * u + basis.up[i] * v + basis.forward[i]) * w;
                normal[i] = (.6F * basis.right[i] - .25F * basis.up[i] + basis.forward[i]) /
                            std::sqrt(1.F + .6F * .6F + .25F * .25F);
            }
            for (float hard : {0.F, 1.F}) {
                queries.insert(queries.end(), {sample, normal, {0.F, 0.F, isSpot ? 1.F : 0.F, hard}});
                const float lit = delta == 0.F ? 1.F : 0.F;
                expected.push_back(isSpot ? PointQuery{lit, 0, 0, 0} : PointQuery{lit, float(face), u * w, v * w});
            }
        }
    };
    for (unsigned face = 0; face < pointFaces; ++face) {
        const unsigned left = kObjectShadowTileSize + (face % pointColumns) * pointFaceSize;
        const unsigned top = (face / pointColumns) * pointFaceSize;
        for (unsigned y = 1; y + 1 < pointFaceSize; ++y)
            for (unsigned x = 1; x + 1 < pointFaceSize; ++x) {
                if (x > 210 && x < 280 && y > 210 && y < 280) continue;
                atlas[(top + y) * width + left + x] = 63569;
            }
        const auto& basis = pointBasis[face];
        tilted(left, top, face, basis, pointFaceSize, page.worldToClip[0], page.worldToClip[10], page.worldToClip[14]);
        const auto add = [&](float x, float y, float distance, float lit) {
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
    // Orthogonal axes rotated about Y. Both projections share the same
    // translated light position. The plane depth is independent of its basis.
    light.shape.type = LightKind::Spot;
    light.shape.direction = {.6F, 0, .8F};
    light.shape.innerCone = .3F;
    light.shape.outerCone = .61F;
    cfg.localNear = .25F;
    spotRecord = projection(light, cfg, 0).gpu;
    spotRecord.atlasRect = {0, 0, .5F, 1};
    const FaceBasis axes{{.8F, 0, -.6F}, {0, 1, 0}, {.6F, 0, .8F}};
    const float depthA = light.radius / (light.radius - cfg.localNear);
    tilted(0, 0, pointFaces, axes, kObjectShadowTileSize, 1.F / std::tan(light.shape.outerCone),
           depthA, -cfg.localNear * depthA);
    pixels.resize(atlas.size() * sizeof(std::uint16_t));
    std::memcpy(pixels.data(), atlas.data(), pixels.size());
    return page.gpu;
}
} // namespace azurerender::test
