#include "render/features/granular/SurfaceMesh.hpp"

#include <algorithm>
#include <cmath>

namespace azurerender::granular {
namespace {
std::size_t tileIndex(int x, int z) {
    return static_cast<std::size_t>((z + localRadius) * localSide + x + localRadius);
}

std::uint32_t vertex(int x, int z) {
    return (static_cast<std::uint32_t>(z + encodedOrigin) << coordinateBits) |
           static_cast<std::uint32_t>(x + encodedOrigin);
}

bool inWindow(int x, int z) {
    return x >= -windowRadius && x < windowRadius && z >= -windowRadius && z < windowRadius;
}

void regular(std::uint32_t*& out, int x, int z, int size) {
    const auto a = vertex(x, z), b = vertex(x + size, z);
    const auto c = vertex(x, z + size), d = vertex(x + size, z + size);
    *out++ = a; *out++ = c; *out++ = b;
    *out++ = b; *out++ = c; *out++ = d;
}

void grid(std::uint32_t*& out, int x, int z, int size) {
    for (int j = 0; j < tileUnits; j += size)
        for (int i = 0; i < tileUnits; i += size)
            regular(out, x * tileUnits + i, z * tileUnits + j, size);
}

constexpr int coarse = coarseStep;

void transition(std::uint32_t*& out, int x, int z, bool left, bool bottom, bool right, bool top) {
    if (!(left || bottom || right || top)) return regular(out, x, z, coarse);
    const auto center = vertex(x + coarse / 2, z + coarse / 2);
    const auto fan = [&](int startX, int startZ, int dx, int dz, bool fine) {
        const int step = fine ? 1 : coarse;
        for (int i = 0; i < coarse; i += step) {
            *out++ = center;
            *out++ = vertex(startX + i * dx, startZ + i * dz);
            *out++ = vertex(startX + (i + step) * dx, startZ + (i + step) * dz);
        }
    };
    fan(x, z, 0, 1, left);
    fan(x, z + coarse, 1, 0, bottom);
    fan(x + coarse, z + coarse, 0, -1, right);
    fan(x + coarse, z, -1, 0, top);
}
} // namespace

bool Refinement::active(int x, int z) const {
    return x >= -localRadius && x < localRadius && z >= -localRadius && z < localRadius &&
           mask[tileIndex(x, z)];
}

void Activity::relocate(Tile center) {
    const auto previous = expires_;
    clear();
    for (int z = -windowRadius; z < windowRadius; ++z)
        for (int x = -windowRadius; x < windowRadius; ++x) {
            const int u = x + center[0] - center_[0], v = z + center[1] - center_[1];
            if (inWindow(u, v)) expires_[tileIndex(x, z)] = previous[tileIndex(u, v)];
        }
    center_ = center;
}

Refinement Activity::update(const Evolution& step) {
    const auto& data = step.push;
    const auto now = step.next.tick;
    const auto center = step.next.center;
    if (data.shift[2] & Reset) {
        clear();
        center_ = center;
    } else if (center_ != center) relocate(center);
    const auto mark = [&](float x, float z, float radius, float inner = 0.F) {
        const int x0 = static_cast<int>(std::floor(x - radius));
        const int z0 = static_cast<int>(std::floor(z - radius));
        for (int j = z0; j <= z + radius; ++j)
            for (int i = x0; i <= x + radius; ++i) {
                const int u = i - center[0], v = j - center[1];
                if (!inWindow(u, v)) continue;
                const float d = std::hypot(i + .5F - x, j + .5F - z);
                if (d <= radius + .708F && d >= inner - .708F)
                    expires_[tileIndex(u, v)] = now + 36 * stepsPerSecond + 1;
            }
    };
    const auto sweep = [&](const Vec4& t) {
        mark((t[0] + t[2]) * .5F, (t[1] + t[3]) * .5F,
             .55F + .5F * std::hypot(t[0] - t[2], t[1] - t[3]));
    };
    if (data.shift[2] & SoleTracks) {
        if (data.runners[0] > 0) sweep(data.first);
        if (data.runners[1] > 0) sweep(data.second);
    } else if (data.shift[2] & Groove) sweep(data.track);
    else for (const auto& foot : {data.first, data.second})
        if (foot[2] || foot[3]) mark(foot[0], foot[1], .34F);
    if (data.shift[2] & Landing) mark(data.track[0], data.track[1], .7F);
    if (data.pulse[3] > 0)
        mark(data.pulse[0], data.pulse[1], data.pulse[2] + .65F, data.pulse[2] - .65F);

    Refinement result;
    for (std::size_t i = 0; i < expires_.size(); ++i)
        if (expires_[i] > now) result.mask.set(i);
    return result;
}

void writeTemplates(std::uint32_t* indices, Tile* origins) {
    for (int z = 0; z < outerBlock; ++z)
        for (int x = 0; x < outerBlock; ++x)
            grid(indices, x, z, coarse);
    grid(indices, 0, 0, 1);
    *origins++ = {0, 0};
    for (int z = -outerRadius; z < outerRadius; z += outerBlock)
        for (int x = -outerRadius; x < outerRadius; x += outerBlock)
            if (x < -localRadius || x >= localRadius || z < -localRadius || z >= localRadius)
                *origins++ = {x, z};
}

GridDraws writeLocalGrid(std::uint32_t* indices, Tile* origins, const Refinement& tiles) {
    auto* out = indices + fixedIndices;
    unsigned count = 0;
    for (int z = -localRadius; z < localRadius; ++z) {
        for (int x = -localRadius; x < localRadius; ++x) {
            if (tiles.active(x, z)) {
                origins[fineStart + count++] = {x, z};
                continue;
            }
            // Each coarse edge on the active side shares the same sixteen
            // segments with its neighbour. Other edges retain both endpoints.
            for (int j : {0, coarse})
                for (int i : {0, coarse})
                    transition(out, x * tileUnits + i, z * tileUnits + j,
                               !i && tiles.active(x - 1, z), j && tiles.active(x, z + 1),
                               i && tiles.active(x + 1, z), !j && tiles.active(x, z - 1));
        }
    }
    const auto local = static_cast<unsigned>(out - (indices + fixedIndices));
    return {{{blockIndices, 0, outerInstances, 1},
             {fineIndices, blockIndices, count, fineStart},
             {local, fixedIndices, 1, 0}}};
}
} // namespace azurerender::granular
