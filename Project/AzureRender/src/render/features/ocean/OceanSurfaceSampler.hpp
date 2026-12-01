#pragma once

#include "render/features/ocean/GaussianNoise.hpp"
#include "render/features/ocean/GerstnerSurface.hpp"
#include "scene/EnvironmentComponents.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <vector>

namespace azurerender::ocean {

class OceanSurfaceSampler final {
public:
    static constexpr unsigned kGridSize = 256;

    void configure(const OceanSurfaceComponent& settings) {
        const CacheKey key = makeKey(settings);
        if (configured_ && key == key_) return;
        key_ = key;
        configured_ = true;
        preparedTime_ = std::numeric_limits<float>::quiet_NaN();

        train_ = makeGerstnerWaves(settings);
        choppiness_ = settings.choppiness;
        cascades_.clear();

        if (settings.windSpeedMetersPerSecond < 0.05F) return;

        const unsigned cascades = std::clamp(settings.cascadeCount, 1U, 4U);
        const unsigned firstLayer = cascades >= 4U ? 2U : (cascades >= 2U ? 1U : 0U);
        const float patch = settings.patchLengthMeters;
        const std::array<float, 4> lengths{
            patch,
            patch * (17.9F / 4.3F),
            patch * (67.3F / 4.3F),
            patch * (239.0F / 4.3F),
        };

        constexpr double gravity = 9.81;
        constexpr double pi = 3.14159265358979323846;
        constexpr double tau = 2.0 * pi;
        const double speed = settings.windSpeedMetersPerSecond;
        const double azimuth = settings.windDirectionDegrees * pi / 180.0;
        const double fetch = settings.fetchMeters;
        const double peakEnhancement = settings.peakEnhancement;
        const double depth = settings.waterDepthMeters;
        const double secondaryWeight = settings.secondarySwellWeight;
        const double secondaryOffset = settings.secondaryDirectionDegrees * pi / 180.0;
        const double shortFade = settings.shortWaveFadeMeters;
        const double peak = 22.0 * std::cbrt(gravity * gravity / (speed * fetch));

        auto directional = [&](double angle, double ratio, double pk, double swell) {
            double s = ratio < 1.0
                ? 6.97 * std::pow(ratio, 4.06)
                : 9.77 * std::pow(ratio, -2.33 - 1.45 * (speed * pk / gravity - 1.17));
            s = std::clamp(s + 12.0 * swell, 1.0, 80.0);
            const double cosine = std::abs(std::cos(angle * 0.5));
            return 0.5 * std::sqrt((s + 0.25) / pi) * std::pow(cosine, 2.0 * s);
        };
        auto density = [&](double omega, double pk, double heading, double theta, double swell) {
            const double ratio = omega / pk;
            const double sigma = ratio < 1.0 ? 0.07 : 0.09;
            const double peakWeight = std::exp(-0.5 * std::pow((ratio - 1.0) / sigma, 2.0));
            const double alpha = 0.076 * std::pow(gravity * fetch / (speed * speed), -0.22);
            const double j = alpha * gravity * gravity * std::pow(omega, -5.0)
                * std::exp(-1.25 * std::pow(1.0 / ratio, 4.0)) * std::pow(peakEnhancement, peakWeight);
            return j * directional(theta - heading, ratio, pk, swell);
        };
        auto smoothstep = [](double edge0, double edge1, double x) {
            const double t = std::clamp((x - edge0) / (edge1 - edge0), 0.0, 1.0);
            return t * t * (3.0 - 2.0 * t);
        };

        cascades_.reserve(cascades - firstLayer);
        for (unsigned layer = firstLayer; layer < cascades; ++layer) {
            CascadeBand band;
            band.length = lengths[layer];
            const double dk = tau / static_cast<double>(band.length);
            std::mt19937 random(settings.seed + layer);

            for (unsigned z = 0; z < kGridSize; ++z) {
                const int mz = static_cast<int>(z) - (z >= kGridSize / 2 ? static_cast<int>(kGridSize) : 0);
                for (unsigned x = 0; x < kGridSize; ++x) {
                    const auto sample = gaussianNoise(random);
                    const int mx = static_cast<int>(x) - (x >= kGridSize / 2 ? static_cast<int>(kGridSize) : 0);
                    const double m = std::hypot(static_cast<double>(mx), static_cast<double>(mz));
                    if (m == 0.0) continue;
                    if (layer + 1U < cascades && m < 4.0) continue;
                    if (layer > 0U && m >= 4.0 * static_cast<double>(lengths[layer]) / static_cast<double>(lengths[layer - 1U])) continue;
                    const double cutoff = smoothstep(0.5, 1.5, m);
                    if (cutoff == 0.0) continue;

                    const double k = m * dk;
                    const double kd = k * depth;
                    const double th = std::tanh(kd);
                    const double omega = std::sqrt(gravity * k * th);
                    const double theta = std::atan2(static_cast<double>(mz), static_cast<double>(mx));
                    const double spectra = density(omega, peak, azimuth, theta, 0.0)
                        + secondaryWeight * density(omega, peak * 0.78, azimuth + secondaryOffset, theta, 1.0);
                    const double w = omega * std::sqrt(depth / gravity);
                    const double tma = w < 1.0 ? 0.5 * w * w : (w < 2.0 ? 1.0 - 0.5 * (2.0 - w) * (2.0 - w) : 1.0);
                    const double group = 0.5 * gravity * (th + kd * (1.0 - th * th)) / omega;
                    const double variance = tma * spectra * group / k * cutoff * std::exp(-k * k * shortFade * shortFade);
                    const double amp = std::sqrt(std::max(0.0, variance) * 0.5) * dk;
                    if (amp <= 0.0) continue;

                    Mode mode{};
                    mode.mx = static_cast<std::int16_t>(mx);
                    mode.mz = static_cast<std::int16_t>(mz);
                    mode.omega = static_cast<float>(omega);
                    mode.cRe = static_cast<float>(static_cast<double>(static_cast<float>(sample.real())) * amp);
                    mode.cIm = static_cast<float>(static_cast<double>(static_cast<float>(sample.imag())) * amp);
                    mode.dirX = (x == kGridSize / 2) ? 0.0F : static_cast<float>((static_cast<double>(mx) * dk) / k);
                    mode.dirZ = (z == kGridSize / 2) ? 0.0F : static_cast<float>((static_cast<double>(mz) * dk) / k);
                    band.modes.push_back(mode);
                    band.maxAbsMode = std::max(band.maxAbsMode, static_cast<unsigned>(std::max(std::abs(mx), std::abs(mz))));
                }
            }
            band.evolvedRe.resize(band.modes.size());
            band.evolvedIm.resize(band.modes.size());
            cascades_.push_back(std::move(band));
        }
    }

    std::array<float, 3> evaluateFftDisplacement(float u, float v, float seconds, float chopScale = 1.0F) const {
        if (cascades_.empty()) return {0.0F, 0.0F, 0.0F};
        prepareTime(seconds);

        constexpr float tau = 6.2831853071795864769F;
        const float chop = choppiness_ * chopScale;
        float dx = 0.0F;
        float dy = 0.0F;
        float dz = 0.0F;

        std::vector<float> exRe;
        std::vector<float> exIm;
        std::vector<float> ezRe;
        std::vector<float> ezIm;

        for (const auto& band : cascades_) {
            if (band.modes.empty()) continue;
            const unsigned limit = band.maxAbsMode;
            exRe.resize(limit + 1U);
            exIm.resize(limit + 1U);
            ezRe.resize(limit + 1U);
            ezIm.resize(limit + 1U);

            const float dk = tau / band.length;
            const float stepX = dk * u;
            const float stepZ = dk * v;
            const float cx = std::cos(stepX);
            const float sx = std::sin(stepX);
            const float cz = std::cos(stepZ);
            const float sz = std::sin(stepZ);

            exRe[0] = 1.0F;
            exIm[0] = 0.0F;
            ezRe[0] = 1.0F;
            ezIm[0] = 0.0F;
            for (unsigned m = 1; m <= limit; ++m) {
                exRe[m] = exRe[m - 1U] * cx - exIm[m - 1U] * sx;
                exIm[m] = exRe[m - 1U] * sx + exIm[m - 1U] * cx;
                ezRe[m] = ezRe[m - 1U] * cz - ezIm[m - 1U] * sz;
                ezIm[m] = ezRe[m - 1U] * sz + ezIm[m - 1U] * cz;
            }

            const auto count = band.modes.size();
            for (std::size_t i = 0; i < count; ++i) {
                const auto& mode = band.modes[i];
                const unsigned ax = static_cast<unsigned>(mode.mx >= 0 ? mode.mx : -mode.mx);
                const unsigned az = static_cast<unsigned>(mode.mz >= 0 ? mode.mz : -mode.mz);
                const float xr = exRe[ax];
                const float xi = mode.mx >= 0 ? exIm[ax] : -exIm[ax];
                const float zr = ezRe[az];
                const float zi = mode.mz >= 0 ? ezIm[az] : -ezIm[az];
                const float pr = xr * zr - xi * zi;
                const float pi = xr * zi + xi * zr;
                const float hRe = band.evolvedRe[i];
                const float hIm = band.evolvedIm[i];
                dy += 2.0F * (hRe * pr - hIm * pi);
                const float horiz = 2.0F * chop * (hRe * pi + hIm * pr);
                dx -= mode.dirX * horiz;
                dz -= mode.dirZ * horiz;
            }
        }
        return {dx, dy, dz};
    }

    std::array<float, 3> evaluateDisplacement(float u, float v, float seconds, float chopScale = 1.0F) const {
        const auto g = evaluateGerstnerSurface(train_, u, v, seconds);
        const auto fft = evaluateFftDisplacement(u, v, seconds, chopScale);
        return {g.x + fft[0], g.y + fft[1], g.z + fft[2]};
    }

    float sampleHeight(float waterLevel, float x, float z, float seconds) const {
        constexpr float kBuoyChopScale = 0.70F;
        float u = x;
        float v = z;
        for (unsigned i = 0; i < 2; ++i) {
            const auto d = evaluateDisplacement(u, v, seconds, kBuoyChopScale);
            u = x - d[0];
            v = z - d[2];
        }
        return waterLevel + evaluateDisplacement(u, v, seconds, kBuoyChopScale)[1];
    }

private:
    struct Mode {
        std::int16_t mx;
        std::int16_t mz;
        float omega;
        float cRe;
        float cIm;
        float dirX;
        float dirZ;
    };
    struct CascadeBand {
        float length = 1.0F;
        unsigned maxAbsMode = 0;
        std::vector<Mode> modes;
        mutable std::vector<float> evolvedRe;
        mutable std::vector<float> evolvedIm;
    };
    struct CacheKey {
        std::uint32_t cascadeCount = 0;
        std::uint32_t seed = 0;
        std::uint32_t swellCount = 0;
        std::array<float, 15> floats{};
        bool operator==(const CacheKey& other) const {
            return cascadeCount == other.cascadeCount && seed == other.seed &&
                   swellCount == other.swellCount && floats == other.floats;
        }
    };

    static CacheKey makeKey(const OceanSurfaceComponent& s) {
        return {
            s.cascadeCount,
            s.seed,
            s.swellCount,
            {
                s.patchLengthMeters,
                s.windSpeedMetersPerSecond,
                s.windDirectionDegrees,
                s.fetchMeters,
                s.peakEnhancement,
                s.waterDepthMeters,
                s.secondarySwellWeight,
                s.secondaryDirectionDegrees,
                s.shortWaveFadeMeters,
                s.choppiness,
                s.swellLongestMeters,
                s.swellShortestMeters,
                s.swellStrength,
                s.swellSteepness,
                s.waveHeightMeters,
            },
        };
    }

    void prepareTime(float seconds) const {
        if (preparedTime_ == seconds) return;
        preparedTime_ = seconds;
        for (const auto& band : cascades_) {
            const auto count = band.modes.size();
            for (std::size_t i = 0; i < count; ++i) {
                const auto& mode = band.modes[i];
                const float phase = mode.omega * seconds;
                const float c = std::cos(phase);
                const float s = std::sin(phase);
                band.evolvedRe[i] = mode.cRe * c - mode.cIm * s;
                band.evolvedIm[i] = mode.cRe * s + mode.cIm * c;
            }
        }
    }

    bool configured_ = false;
    CacheKey key_{};
    WaveTrain train_{};
    float choppiness_ = 1.0F;
    std::vector<CascadeBand> cascades_;
    mutable float preparedTime_ = std::numeric_limits<float>::quiet_NaN();
};

} // namespace azurerender::ocean
