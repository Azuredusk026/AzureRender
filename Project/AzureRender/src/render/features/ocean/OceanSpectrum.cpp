#include "render/features/ocean/OceanSpectrum.hpp"
#include "render/features/ocean/GaussianNoise.hpp"
#include <bit>
#include <algorithm>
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
double waveDensity(const SpectrumConfig& c,double k,double heading,double speed) {
    const double depthTerm=std::tanh(k*c.depth);
    const double omega=std::sqrt(gravity*k*depthTerm);
    const double peak=22*std::cbrt(gravity*gravity/(speed*c.fetch));
    const double alpha=.076*std::pow(gravity*c.fetch/(speed*speed),-.22);
    const double windAngle=std::atan2(c.wind[1],c.wind[0]);
    auto lobe=[&](double peakFrequency,double direction,double swell){
        const double ratio=omega/peakFrequency,sigma=ratio<1?.07:.09;
        const double peakWeight=std::exp(-.5*std::pow((ratio-1)/sigma,2));
        const double frequency=alpha*gravity*gravity*std::pow(omega,-5)*std::exp(-1.25*std::pow(ratio,-4))*std::pow(c.peakEnhancement,peakWeight);
        const double spread=std::clamp((ratio<1?6.97*std::pow(ratio,4.06):9.77*std::pow(ratio,-2.33-1.45*(speed*peakFrequency/gravity-1.17)))+12*swell,1.,80.);
        const double dir=.5*std::sqrt((spread+.25)/std::numbers::pi)*std::pow(std::abs(std::cos((heading-direction)*.5)),2*spread);
        return frequency*dir;
    };
    const double w=omega*std::sqrt(c.depth/gravity);
    const double tma=w<1?.5*w*w:w<2?1-.5*(2-w)*(2-w):1.;
    const double group=.5*gravity*(depthTerm+k*c.depth*(1-depthTerm*depthTerm))/omega;
    const double cutoff=std::clamp((k*c.longestDetailWavelength/fullTurn-1)/.3,0.,1.);
    const double secondary=lobe(.78*peak,windAngle+c.secondaryAngleDegrees*std::numbers::pi/180,1);
    return (lobe(peak,windAngle,0)+c.secondaryWeight*secondary)*tma*group/k*cutoff*cutoff*(3-2*cutoff)*std::exp(-std::pow(k*c.shortWaveFade,2));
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
    if(config.model==SpectrumModel::TmaJonswap && (!(config.depth>0) || !(config.fetch>=100) ||
        !(config.peakEnhancement>=1&&config.peakEnhancement<=8) || !(config.shortWaveFade>=0) ||
        !(config.longestDetailWavelength>0) || !(config.secondaryWeight>=0&&config.secondaryWeight<=1) ||
        !(config.heightScale>=0) || !std::isfinite(config.depth+config.fetch+config.shortWaveFade+
            config.longestDetailWavelength+config.secondaryAngleDegrees+config.heightScale)))
        throw std::invalid_argument("Invalid finite-depth directional spectrum");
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
            const auto noise = gaussianNoise(random);
            const double kSquared = kx * kx + kz * kz;
            if (kSquared == 0.0) continue;

            const double k = std::sqrt(kSquared);
            if(config.model==SpectrumModel::TmaJonswap){
                initial_[z*n+x]=noise*(dk*n*n*config.heightScale*std::sqrt(.5*waveDensity(config,k,std::atan2(kz,kx),speed)));
                continue;
            }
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
            const double omega = std::sqrt(gravity * k * (config_.model==SpectrumModel::TmaJonswap?std::tanh(k*config_.depth):1.));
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
