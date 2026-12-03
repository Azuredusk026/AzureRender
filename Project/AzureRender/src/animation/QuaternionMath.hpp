#pragma once

#include <array>

namespace azurerender {

inline std::array<float, 4> quaternionProduct(const std::array<float, 4>& a, const std::array<float, 4>& b) {
    return {
        a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
        a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
        a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]
    };
}

inline std::array<float, 4> quaternionConjugate(const std::array<float, 4>& q) {
    return {-q[0], -q[1], -q[2], q[3]};
}

}
