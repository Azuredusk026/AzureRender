#pragma once
#include <complex>
#include <random>
#include <cmath>

namespace azurerender::ocean {
inline std::complex<double> gaussianNoise(std::mt19937& random) {
    constexpr double range = 4294967296.0;
    const double u = (random() + 0.5) / range;
    const double v = (random() + 0.5) / range;
    return std::polar(std::sqrt(-2.0 * std::log(u)), 6.2831853071795864769 * v);
}
} // namespace azurerender::ocean
