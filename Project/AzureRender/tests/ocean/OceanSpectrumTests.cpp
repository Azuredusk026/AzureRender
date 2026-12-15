#include "OceanDftReference.hpp"
#include "render/features/ocean/Jonswap.hpp"
#include "render/features/ocean/FoamTexture.hpp"
#include <iostream>
#include <stdexcept>

using namespace azurerender::ocean;
using azurerender::ocean::test::inverseDft;

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void checkJonswapLimits() {
    constexpr double pi = 3.14159265358979323846;
    for (const double speed : {.05, 100.}) {
        for (const double fetch : {100., 1.e6}) {
            for (const double gamma : {1., 8.}) {
                for (const double floor : {0., 12.}) {
                    const jonswap::Spectrum wind{speed, fetch, gamma, floor};
                    const double peak = wind.peakFrequency();
                    for (const double ratio : {.65, 1., 1.8}) {
                        for (const double offset : {-pi, -.7, .7, pi}) {
                            for (const double weight : {0., 1.}) {
                                const double omega = peak * ratio;
                                const double value = wind.combinedDensity(omega, peak, .2, .6, weight, offset);
                                const double mirror = wind.combinedDensity(omega, peak, -.2, -.6, weight, -offset);
                                check(std::isfinite(value) && value >= 0. && value == mirror,
                                      "JONSWAP limit or mirrored heading mismatch");
                            }
                        }
                    }
                }
            }
        }
    }
    SpectrumConfig calm;
    calm.model = SpectrumModel::TmaJonswap;
    calm.size = 8;
    calm.wind = {0., 0.};
    check(OceanSpectrum(calm).evolve(1.) == std::vector<FrequencySample>(64),
          "Calm JONSWAP spectrum must vanish");
}


void checkJonswapDensity() {
    checkJonswapLimits();
    // Fixed spectral-density samples from a separate double precision evaluation.
    struct Sample {
        double ratio, angle, secondary, minimum, expected;
    };
    constexpr Sample samples[]{
        {.90, .20, 0., 0., .0983293407055753},
        {1., 0., 0., 0., .3629986622644451},
        {1.15, -.45, 1., 0., .22869414057147952},
        {.90, .20, 0., 12., .14586761731087794},
        {1., 0., 0., 12., .401364731872513},
        {1.15, -.45, 1., 12., .19904164071404423},
        {2.1, 1., 1., 12., 9.005779411895521e-5},
        {.65, -.2, 1., 12., .012751670273735092}
    };
    static_assert(jonswap::Spectrum::swellPeakRatio == .78);
    const jonswap::Spectrum slope{12., 45000., 3.3, 12.};
    const double peakOmega = slope.peakFrequency();
    check(std::abs(peakOmega - 1.2380478561870931) < 1.e-12, "JONSWAP peak mismatch");
    const double solo = slope.density(peakOmega, peakOmega, .3, -.1, 0.);
    const double swell = slope.density(peakOmega, .78 * peakOmega, -.2, -.1, 1.);
    check(std::abs(slope.combinedDensity(peakOmega, peakOmega, .3, -.1, .22, -.5) - (solo + .22 * swell)) < 1.e-12,
          "JONSWAP secondary heading or weight mismatch");
    for (const auto& sample : samples) {
        const jonswap::Spectrum wind{12., 45000., 3.3, sample.minimum};
        const double peak = wind.peakFrequency() * (sample.secondary > 0. ? .78 : 1.);
        const double value = wind.density(sample.ratio * peak, peak, 0., sample.angle, sample.secondary);
        check(std::abs(value - sample.expected) < 1.e-12, "JONSWAP spectral density mismatch");
    }
}

void checkFoamDetail() {
    constexpr int n = foamResolution;
    const auto pixels = makeFoamTexture();
    check(pixels.size() == 4 * n * n && pixels == makeFoamTexture(), "Repeatable RGBA foam texture");
    auto texel = [&](int x, int y, int channel) {
        return int(pixels[4 * ((y % n) * n + x % n) + channel]);
    };
    std::array<double, 4> total{}, seam{};
    double along = 0, across = 0;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            for (int c = 0; c < 4; ++c) {
                int dx = std::abs(texel(x, y, c) - texel(x + 1, y, c));
                int dy = std::abs(texel(x, y, c) - texel(x, y + 1, c));
                total[c] += dx + dy;
                if (x + 1 == n) seam[c] += dx;
                if (y + 1 == n) seam[c] += dy;
                if (c == 1) {
                    along += dx;
                    across += dy;
                }
            }
        }
    }
    for (int c = 0; c < 4; ++c) {
        check(total[c] > n * n, "Foam channels must contain detail");
        check(seam[c] * n < 1.5 * total[c], "Discontinuous foam texture border");
    }
    check(across > 2 * along, "Filaments must align with the wind");
}

void checkDftScale() {
    std::vector<FrequencySample> input(16);
    input[0][Height] = 32.0;
    input[1][Height] = input[3][Height] = 8.0;
    const auto spatial = inverseDft(input, 4);
    constexpr std::array<double, 4> expected{3.0, 2.0, 1.0, 2.0};
    for (unsigned i = 0; i < spatial.size(); ++i) {
        check(std::abs(spatial[i][Height] - expected[i % 4]) < 1e-12, "Inverse DFT sign or area normalization");
    }
}
}

int main() try {
    checkJonswapDensity();
    checkFoamDetail();
    checkDftScale();
    constexpr unsigned n = 8;
    SpectrumConfig config{n, 96.0, {14.0, 0.0}, 0.002, 12345};
    const OceanSpectrum windX(config);
    const auto spectrum = windX.evolve(2.25);
    check(spectrum == OceanSpectrum(config).evolve(2.25), "Seed must reproduce the spectrum");
    check(spectrum != windX.evolve(2.75), "Time must evolve the spectrum");
    config.wind = {0.0, 14.0};
    const auto windZ = OceanSpectrum(config).evolve(2.25);
    check(std::abs(spectrum[1][Height]) > 0.01 && std::abs(spectrum[n][Height]) == 0.0 &&
          std::abs(windZ[1][Height]) == 0.0 && std::abs(windZ[n][Height]) > 0.01,
          "Rotated wind must rotate supported wave directions");
    config.wind = {0.0, 0.0};
    check(OceanSpectrum(config).evolve(2.25) == std::vector<FrequencySample>(n * n),
          "Zero wind must produce zero displacement");
    for (unsigned z = 0; z < n; ++z) {
        for (unsigned x = 0; x < n; ++x) {
            const auto& value = spectrum[z * n + x];
            const auto& opposite = spectrum[((n - z) % n) * n + (n - x) % n];
            for (unsigned channel = 0; channel < value.size(); ++channel) {
                check(std::abs(value[channel] - std::conj(opposite[channel])) < 1e-12,
                      "Every displacement band must have Hermitian symmetry");
            }
        }
    }
    check(spectrum.front() == FrequencySample{}, "The DC displacement must vanish");
    double largestImaginary = 0.0;
    for (const auto& sample : inverseDft(spectrum, n)) {
        for (auto component : sample) {
            check(std::isfinite(component.real()), "Spatial displacement must be finite");
            largestImaginary = std::max(largestImaginary, std::abs(component.imag()));
        }
    }
    check(largestImaginary < 1e-12, "Spatial displacement must be real");
    config.size = 6;
    try {
        OceanSpectrum invalid(config);
        throw std::runtime_error("A non-power-of-two grid was accepted");
    } catch (const std::invalid_argument&) {}
    std::cout << "Ocean DFT size=" << n << " maxImaginary=" << largestImaginary << '\n';
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
