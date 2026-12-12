#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace azurerender::ocean {
inline constexpr int foamResolution = 1024;

// A periodic linear texture in the wind frame. R is porous foam density,
// G is a field of long filaments, BA encode the signed micro-normal slope.
inline std::vector<std::uint8_t> makeFoamTexture() {
    constexpr int size = foamResolution;
    constexpr int mask = size - 1;
    std::mt19937 random(0x38ac91u);
    auto unit = [&] { return static_cast<float>(random() >> 8) / 16777216.F; };
    auto index = [](int x, int y) { return (y & mask) * size + (x & mask); };
    auto smooth = [](float t) { return t * t * (3.F - 2.F * t); };
    std::vector<float> density(size * size, .5F);
    std::vector<float> strands(size * size, .5F);
    std::vector<float> curl(size * size, 0.F);

    auto addBand = [&](std::vector<float>& field, int nx, int ny, float amplitude) {
        std::vector<float> values(nx * ny);
        for (float& value : values) value = unit() - .5F;
        for (int y = 0; y < size; ++y) {
            float v = static_cast<float>(y * ny) / size;
            int row = static_cast<int>(v);
            int row0 = row * nx, row1 = ((row + 1) % ny) * nx;
            float fy = smooth(v - row);
            for (int x = 0; x < size; ++x) {
                float u = static_cast<float>(x * nx) / size;
                int col = static_cast<int>(u), next = (col + 1) % nx;
                float fx = smooth(u - col);
                float a = values[row0 + col] * (1.F - fx) + values[row0 + next] * fx;
                float b = values[row1 + col] * (1.F - fx) + values[row1 + next] * fx;
                field[y * size + x] += amplitude * (a * (1.F - fy) + b * fy);
            }
        }
    };
    addBand(curl, 5, 8, 45.F);
    addBand(curl, 13, 18, 13.F);
    addBand(curl, 49, 64, 3.F);
    addBand(strands, 9, 95, .72F);
    addBand(strands, 24, 211, .52F);
    addBand(strands, 82, 414, .38F);
    addBand(density, 18, 24, .58F);
    addBand(density, 51, 66, .48F);
    addBand(density, 133, 158, .41F);
    addBand(density, 385, 431, .38F);

    // Scatter independent overlapping bubble depressions with soft raised rims.
    // Each stamp wraps across the tile and is independent of the noise lattice.
    for (int bubble = 0; bubble < 36000; ++bubble) {
        float cx = unit() * size, cy = unit() * size;
        float r = unit();
        float radius = 1.05F + 5.8F * r * r * r * r;
        float depth = .28F + unit() * .42F;
        int extent = static_cast<int>(std::ceil(radius * 1.2F));
        for (int y = int(cy) - extent; y <= int(cy) + extent; ++y) {
            for (int x = int(cx) - extent; x <= int(cx) + extent; ++x) {
                float dx = (x - cx) / radius, dy = (y - cy) / radius;
                float d2 = dx * dx + dy * dy;
                float rim = std::max(0.F, 1.F - 2.8F * std::abs(d2 - .94F));
                density[index(x, y)] += .18F * rim - depth * std::max(0.F, 1.F - d2);
            }
        }
    }

    auto encode = [](float value) {
        return static_cast<std::uint8_t>(255.F * std::clamp(value, 0.F, 1.F) + .5F);
    };
    std::vector<std::uint8_t> rgba(size * size * 4);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            int i = index(x, y);
            float v = y + curl[i];
            int row = static_cast<int>(std::floor(v));
            float f = v - row;
            float silk = strands[index(x, row)] * (1.F - f) + strands[index(x, row + 1)] * f;
            rgba[4 * i] = encode(density[i] + .10F);
            rgba[4 * i + 1] = encode(silk);
            rgba[4 * i + 2] = encode(.5F + .8F * (density[index(x - 1, y)] - density[index(x + 1, y)]));
            rgba[4 * i + 3] = encode(.5F + .8F * (density[index(x, y - 1)] - density[index(x, y + 1)]));
        }
    }
    return rgba;
}
} // namespace azurerender::ocean
