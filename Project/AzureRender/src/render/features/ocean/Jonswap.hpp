#pragma once

#include <algorithm>
#include <cmath>

namespace azurerender::ocean::jonswap {
using std::abs;
using std::clamp;
using std::cos;
using std::exp;
using std::max;
using std::pow;
using std::sqrt;

struct Spectrum {
    static constexpr double g = 9.81;
    static constexpr double pi = 3.14159265358979323846;
    double windSpeed;
    double windFetch;
    double peakEnhancement;
    double directionalFloor;

    double peakFrequency() const {
        return peakFactor * std::cbrt(g * g / (windSpeed * windFetch));
    }

    double combinedDensity(double omega, double peak, double heading, double theta,
                           double secondaryWeight, double secondaryOffset) const {
        const double primary = density(omega, peak, heading, theta, 0.);
        const double secondary = density(omega, peak * swellPeakRatio, heading + secondaryOffset, theta, 1.);
        return primary + secondaryWeight * secondary;
    }

#include "../../../../shaders/features/ocean/ocean_jonswap.glsl"
};
} // namespace azurerender::ocean::jonswap
