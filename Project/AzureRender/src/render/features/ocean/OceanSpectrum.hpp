#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <vector>

namespace azurerender::ocean {
// Positive spatial phase requires negative FFT time on a sloping shore.
// Foam transport and the Gerstner train use forward simulation time.
struct SpectrumPropagation {
    bool sloping = false;
    constexpr float fftTime(float seconds) const { return sloping ? -seconds : seconds; }
    constexpr float directionalFloor() const { return sloping ? 12.F : 0.F; }
};

enum class SpectrumModel { Phillips, TmaJonswap };
struct SpectrumConfig {
    std::uint32_t size = 64;
    double patchLength = 128.0;
    std::array<double, 2> wind{12.0, 0.0};  // World X and Z, metres per second.
    double amplitude = 0.002;
    std::uint32_t seed = 1;
    SpectrumModel model=SpectrumModel::Phillips;
    double depth=35,fetch=45000,peakEnhancement=3.3,secondaryWeight=.22,secondaryAngleDegrees=32;
    double shortWaveFade=.12,heightScale=1;
    double directionalFloor = 0.;
};

// Row-major unshifted Fourier coefficients. World Z indexes the rows.
using FrequencySample = std::array<std::complex<double>, 3>;
enum Axis : std::size_t { HorizontalX, Height, HorizontalZ };

class OceanSpectrum {
public:
    explicit OceanSpectrum(const SpectrumConfig& config);
    const SpectrumConfig& config() const noexcept { return config_; }
    std::vector<FrequencySample> evolve(double seconds) const;

private:
    SpectrumConfig config_;
    std::vector<std::complex<double>> initial_;
};
}
