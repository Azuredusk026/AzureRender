#include "render/features/ocean/OceanSpectrum.hpp"
#include <bit>
#include <cmath>
#include <numbers>
#include <random>
#include <stdexcept>

namespace azurerender::ocean {
namespace {
constexpr double gravity = 9.81;
constexpr double fullTurn = 2.0 * std::numbers::pi;

double signedMode(std::uint32_t index, std::uint32_t size) {
    return static_cast<int>(index) - (index >= size / 2 ? static_cast<int>(size) : 0);
}

std::complex<double> gaussian(std::mt19937& random) {
    constexpr double range = 4294967296.0;
    const double u = (random() + 0.5) / range;
    const double v = (random() + 0.5) / range;
    return std::polar(std::sqrt(-2.0 * std::log(u)), fullTurn * v);
}
}

OceanSpectrum::OceanSpectrum(const SpectrumConfig& config) : config_(config) {
    const auto n = config.size;
    if (!std::has_single_bit(n) || n < 2 || n > 1024 ||
        !std::isfinite(config.patchLength) || config.patchLength < 1.0 || config.patchLength > 1e6 ||
        !std::isfinite(config.amplitude) || config.amplitude < 0.0 || config.amplitude > 1.0) {
        throw std::invalid_argument("Invalid ocean spectrum grid, patch length or amplitude");
    }
    const double speed = std::hypot(config.wind[0], config.wind[1]);
    if (!std::isfinite(speed) || speed > 300.0) {
        throw std::invalid_argument("Invalid ocean wind speed");
    }
    initial_.resize(n * n);
    if (speed == 0.0 || config.amplitude == 0.0) return;

    const double dk = fullTurn / config.patchLength;
    const double windLength = speed * speed / gravity;
    const double wx = config.wind[0] / speed;
    const double wz = config.wind[1] / speed;
    const double normalization = std::sqrt(config.amplitude / 2.0) * dk * n * n;
    std::mt19937 random(config.seed);
    for (std::uint32_t z = 0; z < n; ++z) {
        const double kz = signedMode(z, n) * dk;
        for (std::uint32_t x = 0; x < n; ++x) {
            const double kx = signedMode(x, n) * dk;
            const auto noise = gaussian(random);
            const double kSquared = kx * kx + kz * kz;
            if (kSquared == 0.0) continue;

            const double k = std::sqrt(kSquared);
            const double alignment = std::abs((kx * wx + kz * wz) / k);
            const double cutoff = 1.0 / (k * windLength);
            // Phillips spectrum with a short-wave damping length in metres.
            const double envelope = std::exp(-0.5 * (cutoff * cutoff + 0.01 * kSquared));
            initial_[z * n + x] = noise * (normalization * alignment * envelope / kSquared);
        }
    }
}

std::vector<FrequencySample> OceanSpectrum::evolve(double seconds) const {
    if (!std::isfinite(seconds)) throw std::invalid_argument("Invalid ocean time");
    const auto n = config_.size;
    const double dk = fullTurn / config_.patchLength;
    std::vector<FrequencySample> result(n * n);
    for (std::uint32_t z = 0; z < n; ++z) {
        const double kz = signedMode(z, n) * dk;
        for (std::uint32_t x = 0; x < n; ++x) {
            const double kx = signedMode(x, n) * dk;
            const double k = std::hypot(kx, kz);
            if (k == 0.0) continue;

            const auto index = z * n + x;
            const auto opposite = ((n - z) % n) * n + (n - x) % n;
            const double omega = std::sqrt(gravity * k);
            const double phase = std::remainder(seconds, fullTurn / omega) * omega;
            const auto rotation = std::polar(1.0, phase);
            const auto height = initial_[index] * rotation + std::conj(initial_[opposite] * rotation);
            auto& output = result[index];
            output[Height] = height;
            // On an aliased Nyquist axis the odd multiplier is zero.
            if (x != n / 2) output[HorizontalX] = std::complex<double>(0.0, -kx / k) * height;
            if (z != n / 2) output[HorizontalZ] = std::complex<double>(0.0, -kz / k) * height;
        }
    }
    return result;
}
}
