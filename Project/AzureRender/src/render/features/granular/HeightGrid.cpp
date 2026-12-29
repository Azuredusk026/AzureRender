#include "render/features/granular/HeightGrid.hpp"
#include "assets/GltfLoader.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace azurerender::granular {
HeightGrid readHeightGrid(const LoadedAsset* mesh) {
    if (!mesh) return {{0, 0, 1, 2}, std::vector<Vec4>(4)};
    const auto count = mesh->vertices.size();
    if (mesh->hasSkin || mesh->morphTargetCount || count < 4 || count > 1025 * 1025)
        throw std::invalid_argument("Height grid requires 2..1025 samples per side and a rigid mesh");
    const auto n = static_cast<int>(std::round(std::sqrt(static_cast<double>(count))));
    if (static_cast<std::size_t>(n * n) != count)
        throw std::invalid_argument("Height grid requires a square array of vertices");
    float x0 = 1.e6F, z0 = 1.e6F, x1 = -1.e6F, z1 = -1.e6F;
    for (const auto& v : mesh->vertices) {
        const auto& p = v.position;
        for (float value : p)
            if (!std::isfinite(value) || std::abs(value) > 1.e5F)
                throw std::invalid_argument("Invalid height grid coordinates");
        x0 = std::min(x0, p[0]);
        x1 = std::max(x1, p[0]);
        z0 = std::min(z0, p[2]);
        z1 = std::max(z1, p[2]);
    }
    const float step = (x1 - x0) / (n - 1);
    if (step < .025F || step > 20 || std::abs((z1 - z0) - (x1 - x0)) > step * .002F)
        throw std::invalid_argument("Height grid requires uniform XZ spacing");
    HeightGrid result;
    result.chart = {x0, z0, 1.F / step, static_cast<float>(n)};
    result.samples.resize(count, {std::numeric_limits<float>::quiet_NaN(), 0, 0, 0});
    for (const auto& v : mesh->vertices) {
        const float u = (v.position[0] - x0) / step, t = (v.position[2] - z0) / step;
        const int x = static_cast<int>(std::round(u)), z = static_cast<int>(std::round(t));
        if (x < 0 || z < 0 || x >= n || z >= n || std::abs(u - x) > .002F || std::abs(t - z) > .002F)
            throw std::invalid_argument("Vertex between height grid samples");
        auto& sample = result.samples[z * n + x];
        if (std::isfinite(sample[0])) throw std::invalid_argument("Duplicate XZ in height grid");
        sample[0] = v.position[1];
    }
    const auto h = [&](int x, int z) {
        return result.samples[std::clamp(z, 0, n - 1) * n + std::clamp(x, 0, n - 1)][0];
    };
    for (int z = 0; z < n; ++z) {
        for (int x = 0; x < n; ++x) {
            auto& sample = result.samples[z * n + x];
            sample[1] = (h(x + 1, z) - h(x - 1, z)) * (.5F / step);
            sample[2] = (h(x, z + 1) - h(x, z - 1)) * (.5F / step);
            sample[3] = (4.F * h(x, z) - h(x + 1, z) - h(x - 1, z)
                       - h(x, z + 1) - h(x, z - 1)) / (step * step);
        }
    }
    return result;
}
} // namespace azurerender::granular
