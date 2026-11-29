#pragma once

#include "render/features/ocean/OceanSpectrum.hpp"
#include <cmath>
#include <numbers>
#include <span>

namespace azurerender::ocean::test {
inline std::vector<FrequencySample> inverseDft(std::span<const FrequencySample> spectrum, unsigned size) {
    std::vector<FrequencySample> samples(spectrum.size());
    const double scale = 1.0 / (size * size);
    for (unsigned z = 0; z < size; ++z) {
        for (unsigned x = 0; x < size; ++x) {
            auto& output = samples[z * size + x];
            for (unsigned kz = 0; kz < size; ++kz) {
                for (unsigned kx = 0; kx < size; ++kx) {
                    const double angle = 2.0 * std::numbers::pi * (x * kx + z * kz) / size;
                    const auto basis = std::polar(scale, angle);
                    for (unsigned channel = 0; channel < output.size(); ++channel) {
                        output[channel] += spectrum[kz * size + kx][channel] * basis;
                    }
                }
            }
        }
    }
    return samples;
}
}
