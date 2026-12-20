#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace azurerender {

struct CascadeDepthFit {
    float eyeDistance;
    float nearPlane;
    float farPlane;
};

// Receiver XY stays fixed. Casters may lie one shadow-distance upstream
// of the receiver sphere, including geometry outside the camera slice.
inline CascadeDepthFit computeCascadeDepthFit(float radius, float casterDistance) {
    if (!std::isfinite(radius) || radius <= 0 || !std::isfinite(casterDistance) || casterDistance < 0)
        throw std::invalid_argument("Invalid cascade depth coverage");
    const float upstream = std::max(radius * 2.F, radius + casterDistance);
    const CascadeDepthFit result{upstream + .1F, .1F, upstream + radius * 2.1F};
    if (!std::isfinite(result.eyeDistance) || !std::isfinite(result.farPlane) || result.farPlane <= result.nearPlane)
        throw std::invalid_argument("Overflowing cascade depth coverage");
    return result;
}

namespace detail {
inline float cascadeSplitDistance(float nearPlane, float farPlane, std::size_t index,
                                  std::size_t count, float logarithmicWeight) {
    const float fraction = static_cast<float>(index) / static_cast<float>(count);
    const float logarithmic = nearPlane * std::pow(farPlane / nearPlane, fraction);
    const float uniform = nearPlane + (farPlane - nearPlane) * fraction;
    return std::max(logarithmicWeight * logarithmic + (1.0F - logarithmicWeight) * uniform, nearPlane);
}
} // namespace detail

inline std::vector<float> computeCascadeSplits(float nearPlane,
                                               float farPlane,
                                               std::size_t cascadeCount,
                                               float logarithmicWeight) {
    if (!(nearPlane > 0.0F) || !(farPlane > nearPlane) || cascadeCount == 0
        || logarithmicWeight < 0.0F || logarithmicWeight > 1.0F) {
        throw std::invalid_argument("Invalid cascade split parameters");
    }
    std::vector<float> splits;
    splits.reserve(cascadeCount);
    for (std::size_t i = 1; i <= cascadeCount; ++i) {
        splits.push_back(detail::cascadeSplitDistance(nearPlane, farPlane, i, cascadeCount, logarithmicWeight));
    }
    splits.back() = farPlane;
    return splits;
}

struct ShadowCascadeFractions {
    std::optional<std::array<float, 1>> two;
    std::optional<std::array<float, 3>> four;

    static void validateRange(float nearPlane, float farPlane) {
        if (!(nearPlane > 0 && farPlane > nearPlane && std::isfinite(farPlane)))
            throw std::invalid_argument("Invalid shadow cascade range");
    }

    bool empty() const noexcept { return !two && !four; }

    template<std::size_t N>
    static std::array<float, 4> distances(const std::array<float, N>& fractions, float nearPlane, float farPlane) {
        static_assert(N == 1 || N == 3);
        validateRange(nearPlane, farPlane);
        std::array<float, 4> result{};
        float previous = nearPlane;
        for (std::size_t i = 0; i < N; ++i) {
            const float value = fractions[i];
            const float distance = nearPlane + value * (farPlane - nearPlane);
            // A strictly increasing fraction may still round to an unusable interval.
            if (!(value > 0 && value < 1 && distance > previous && distance < farPlane))
                throw std::invalid_argument("Shadow cascade fractions must give distinct increasing interior distances");
            result[i] = distance;
            previous = distance;
        }
        result[N] = farPlane;
        return result;
    }

    void validate(float nearPlane, float farPlane) const {
        if (two) distances(*two, nearPlane, farPlane);
        if (four) distances(*four, nearPlane, farPlane);
    }

    // Zero entries mark inactive slices. A missing tier keeps the existing practical split scheme.
    std::array<float, 4> resolve(float nearPlane, float farPlane, std::size_t count) const {
        std::array<float, 4> result{};
        if (!count) return result;
        if (count != 2 && count != 4) throw std::invalid_argument("Expected two or four main light cascades");
        if (count == 2 && two) return distances(*two, nearPlane, farPlane);
        if (count == 4 && four) return distances(*four, nearPlane, farPlane);
        validateRange(nearPlane, farPlane);
        for (std::size_t i = 1; i < count; ++i)
            result[i - 1] = detail::cascadeSplitDistance(nearPlane, farPlane, i, count, 0.65F);
        result[count - 1] = farPlane;
        return result;
    }
};

}  // namespace azurerender
