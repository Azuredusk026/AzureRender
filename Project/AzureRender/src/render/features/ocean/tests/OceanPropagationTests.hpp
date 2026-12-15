#pragma once

#include "render/features/ocean/OceanSurfaceSampler.hpp"

#include <limits>
#include <stdexcept>

namespace azurerender::test {

inline void verifyOceanPropagation() {
    using namespace ocean;
    constexpr SpectrumPropagation flat{false}, slope{true};
    static_assert(flat.fftTime(2.5F) == 2.5F && flat.directionalFloor() == 0.F);
    static_assert(slope.fftTime(2.5F) == -2.5F && slope.directionalFloor() == 12.F);

    OceanSurfaceComponent sea;
    sea.cascadeCount = 4;
    sea.windDirectionDegrees = 31.F;
    sea.secondaryDirectionDegrees = -67.F;
    sea.secondarySwellWeight = .48F;
    ShorelineComponent shore;
    OceanSurfaceSampler sampler;
    constexpr float u = 3.25F, v = -1.75F, seconds = 2.25F;
    const auto sample = [&] { return sampler.evaluateFftDisplacement(u, v, seconds); };
    sampler.configure(sea);
    const auto open = sample();
    sampler.configure(sea, &shore);
    if (sample() != open) throw std::runtime_error("Optical shore changed FFT displacement");

    shore.beachGrade = .108F;
    sampler.configure(sea, &shore);
    const auto incoming = sample();
    OceanSurfaceSampler fresh;
    fresh.configure(sea, &shore);
    if (incoming == open || incoming != fresh.evaluateFftDisplacement(u, v, seconds))
        throw std::runtime_error("Same-time shore activation kept stale coefficients");

    const auto train = evaluateGerstnerSurface(makeGerstnerWaves(sea), u, v, seconds);
    const std::array<float, 3> expected{train.x + incoming[0], train.y + incoming[1], train.z + incoming[2]};
    if (sampler.evaluateDisplacement(u, v, seconds) != expected)
        throw std::runtime_error("Sloping shore reversed Gerstner time");

    shore.enabled = false;
    sampler.configure(sea, &shore);
    if (sample() != open) throw std::runtime_error("Disabled shore kept the incoming spectrum");
    shore.enabled = true;
    sampler.configure(sea, &shore);
    if (sample() != incoming) throw std::runtime_error("Reactivated shore changed the seeded spectrum");
    sampler.configure(sea);
    if (sample() != open) throw std::runtime_error("Detached shore changed open water");

    for (double value : {-1., 81., std::numeric_limits<double>::quiet_NaN()}) {
        SpectrumConfig config;
        config.model = SpectrumModel::TmaJonswap;
        config.directionalFloor = value;
        try {
            OceanSpectrum invalid(config);
        } catch (const std::invalid_argument&) {
            continue;
        }
        throw std::runtime_error("Invalid directional floor was accepted");
    }
}

} // namespace azurerender::test
