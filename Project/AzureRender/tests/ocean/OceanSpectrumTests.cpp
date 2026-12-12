#include "OceanDftReference.hpp"
#include "render/features/ocean/FoamTexture.hpp"
#include <iostream>
#include <stdexcept>

using namespace azurerender::ocean;
using azurerender::ocean::test::inverseDft;

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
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
