#pragma once

#include "assets/GltfLoader.hpp"
#include "render/SceneGeometryView.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

namespace azurerender::ocean {

// Project marked opaque triangles onto the same metre grid as the solver.
// Extra rows permit camera tracking without rasterising the scene every frame.
class ShoreObstacles {
    using Four = std::array<float, 4>;
    using Point = std::array<float, 3>;
    using Instance = RendererSceneState::Pickable;
    struct Placement {
        std::uintptr_t mesh;
        std::array<float, 16> model;
        bool operator==(const Placement& other) const {
            return mesh == other.mesh && model == other.model;
        }
    };
    struct Cache {
        std::vector<Placement> placements;
        std::vector<float> heights;
        Four chart{}, bed{};
        std::uint64_t revision = 0;
        int first = 0;
    };

public:
    static constexpr int columns = 128, rows = 512;
    struct Slice {
        const float* heights;
        std::uint64_t revision;
        int row;
    };

    Slice update(const RenderGraphBlackboard& board, const std::vector<std::string>& nodes,
                 const Four& bed, const Four& grid, float level) {
        std::vector<const Instance*> instances;
        std::vector<Placement> placements;
        if (!nodes.empty()) {
            const auto& geometry = board.require(sceneGeometryView);
            for (const auto& item : geometry.instances) {
                if (std::find(nodes.begin(), nodes.end(), item.node) == nodes.end()) continue;
                if (!item.asset || item.asset->hasSkin || item.asset->morphTargetCount || !item.asset->animations.empty())
                    throw std::invalid_argument("Shore obstacle requires a static mesh: " + item.node);
                instances.push_back(&item);
                // Keep identity only. No borrowed geometry is dereferenced after declaration.
                placements.push_back({reinterpret_cast<std::uintptr_t>(item.asset), item.model});
            }
        }
        const Four chart{grid[0], grid[2], grid[3], level};
        const int row = static_cast<int>(std::round(grid[1] / grid[3]));
        pending_.reset();
        const bool changed = placements != current_.placements || chart != current_.chart || bed != current_.bed;
        if (changed || (!instances.empty() && (row < current_.first || row > current_.first + 2 * guard))) {
            const int first = row - guard;
            auto heights = instances.empty() ? std::vector<float>{} : bake(instances, bed, chart, first);
            // Only a different bed invalidates simulation history. A recentered
            // cache changes the CPU address, not the surface at a world point.
            pending_ = Cache{std::move(placements), std::move(heights), chart, bed,
                             changed ? ++revision_ : current_.revision, first};
        }
        const auto& result = pending_ ? *pending_ : current_;
        const auto* data = result.heights.empty() ? nullptr : result.heights.data() + (row - result.first) * columns;
        return {data, result.revision, row};
    }

    void submitted() noexcept {
        if (pending_) current_ = std::move(*pending_);
        pending_.reset();
    }
    void abandoned() noexcept { pending_.reset(); }

private:
    static constexpr int guard = rows / 4, height = rows + 2 * guard;
    static constexpr float empty = -1.e6F;
    using Samples = std::array<float, 9>;

    static Point project(const Instance& item, const Point& v, const Four& bed, const Four& chart, int first) {
        const auto& m = item.model;
        const auto world = [&](int i) { return m[i]*v[0] + m[4+i]*v[1] + m[8+i]*v[2] + m[12+i]; };
        const float x = world(0), z = world(2);
        const Point point{(bed[0]*x + bed[1]*z - bed[2] - chart[0]) / chart[1],
                          (bed[1]*x - bed[0]*z) / chart[2] - first, world(1) - chart[3]};
        for (float value : point)
            if (!std::isfinite(value)) throw std::invalid_argument("Non-finite shore obstacle");
        return point;
    }

    static void raster(std::vector<Samples>& samples, const Point& a, const Point& b, const Point& c) {
        const float x0 = std::max(0.F, std::min({a[0], b[0], c[0]}));
        const float y0 = std::max(0.F, std::min({a[1], b[1], c[1]}));
        const float x1 = std::min(float(columns), std::max({a[0], b[0], c[0]}));
        const float y1 = std::min(float(height), std::max({a[1], b[1], c[1]}));
        if (x0 >= x1 || y0 >= y1) return;
        const float bx = b[0] - a[0], by = b[1] - a[1], cx = c[0] - a[0], cy = c[1] - a[1];
        const float area = bx * cy - by * cx;
        if (std::abs(area) < 1.e-7F) return;
        for (int y = static_cast<int>(y0); y < y1; ++y) {
            for (int x = static_cast<int>(x0); x < x1; ++x) {
                auto& cell = samples[y * columns + x];
                for (int i = 0; i < 9; ++i) {
                    const float px = x + (i % 3 + .5F) / 3.F - a[0];
                    const float py = y + (i / 3 + .5F) / 3.F - a[1];
                    const float u = (px * cy - py * cx) / area;
                    const float v = (py * bx - px * by) / area;
                    if (u >= -1.e-5F && v >= -1.e-5F && u + v <= 1.00001F)
                        cell[i] = std::max(cell[i], a[2] + u * (b[2] - a[2]) + v * (c[2] - a[2]));
                }
            }
        }
    }

    static std::vector<float> bake(const std::vector<const Instance*>& instances, const Four& bed,
                                   const Four& chart, int first) {
        std::vector<Samples> samples(columns * height);
        for (auto& cell : samples) cell.fill(empty);
        std::vector<Point> points;
        for (const auto* item : instances) {
            const auto& mesh = *item->asset;
            points.clear();
            points.reserve(mesh.vertices.size());
            for (const auto& v : mesh.vertices) points.push_back(project(*item, v.position, bed, chart, first));
            for (const auto& p : mesh.primitives) {
                if (mesh.materials.at(p.materialIndex).alphaMode != AssetAlphaMode::Opaque) continue;
                if (p.indexCount % 3 || std::size_t(p.firstIndex) + p.indexCount > mesh.indices.size())
                    throw std::invalid_argument("Invalid shore obstacle triangles");
                const auto vertex = [&](unsigned i) -> const Point& {
                    return points.at(mesh.indices[p.firstIndex + i]);
                };
                for (unsigned i = 0; i < p.indexCount; i += 3)
                    raster(samples, vertex(i), vertex(i + 1), vertex(i + 2));
            }
        }
        // The median preserves narrow channels; a single corner sample
        // must not turn a pebble into an impermeable cell.
        std::vector<float> result;
        result.reserve(samples.size());
        for (auto& cell : samples) {
            std::nth_element(cell.begin(), cell.begin() + 4, cell.end());
            result.push_back(cell[4]);
        }
        return result;
    }

    Cache current_;
    std::optional<Cache> pending_;
    std::uint64_t revision_ = 0;
};

} // namespace azurerender::ocean
