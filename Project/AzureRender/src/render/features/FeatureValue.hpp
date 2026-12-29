#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <optional>
#include <type_traits>

namespace azurerender::feature {
inline void requireRange(float value, float low, float high, const char* field) {
    if (!std::isfinite(value) || value < low || value > high)
        throw std::invalid_argument(std::string(field) + " must be within " + std::to_string(low) + " and " +
                                    std::to_string(high));
}

// Only the level name is optional. A vector pair has two editor controls.
struct Control {
    const char* level;
    const char* name;
    const char* label;
    const char* second = nullptr;
    const char* secondLabel = nullptr;
};

template <class T> void validateControl(const Control& spec, const T& value, double low, double high) {
    const auto check = [&](float number) {
        requireRange(number, static_cast<float>(low), static_cast<float>(high), spec.name);
    };
    if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>)
        check(static_cast<float>(value));
    else if constexpr (std::is_same_v<T, std::optional<float>>) {
        if (value) check(*value);
    } else {
        for (float number : value)
            check(number);
    }
}

template <class T> void validateControls(const T& value) {
    T::controls([&](Control spec, auto member, double low, double high) {
        validateControl(spec, value.*member, low, high);
    });
}

// Take exact endpoints. In particular, the source is a value snapshot,
// never a reference to an interpolated value from a previous camera.
inline void blend(float& value, float target, float weight) {
    value = weight == 1 ? target : value + (target - value) * weight;
}
template <std::size_t N> void blend(std::array<float, N>& value, const std::array<float, N>& target, float weight) {
    for (std::size_t i = 0; i < N; ++i)
        blend(value[i], target[i], weight);
}
template <class T> void blendDiscrete(T& value, T target, float weight) {
    if (weight >= .5F) value = target;
}
inline void blend(bool& value, bool target, float weight) {
    blendDiscrete(value, target, weight);
}

template <class T> void blendControls(T& value, const T& source, float weight) {
    T::controls([&](Control, auto member, double, double) {
        if constexpr (std::is_enum_v<std::decay_t<decltype(value.*member)>>)
            blendDiscrete(value.*member, source.*member, weight);
        else
            blend(value.*member, source.*member, weight);
    });
}
} // namespace azurerender::feature
