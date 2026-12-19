#pragma once

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace azurerender::internal {

using Matrix4 = std::array<float, 16>;
using Vector3 = std::array<float, 3>;

inline Matrix4 multiply(const Matrix4& left, const Matrix4& right) {
    Matrix4 result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            for (std::size_t inner = 0; inner < 4; ++inner) {
                result[column * 4 + row] +=
                    left[inner * 4 + row] * right[column * 4 + inner];
            }
        }
    }
    return result;
}

inline Vector3 subtract(const Vector3& left, const Vector3& right) {
    return {left[0] - right[0], left[1] - right[1], left[2] - right[2]};
}

inline Vector3 addVectors(const Vector3& left, const Vector3& right) {
    return {left[0] + right[0], left[1] + right[1], left[2] + right[2]};
}

inline Vector3 scaleVector(const Vector3& value, const float scalar) {
    return {value[0] * scalar, value[1] * scalar, value[2] * scalar};
}

inline float dot(const Vector3& left, const Vector3& right) {
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

inline Vector3 cross(const Vector3& left, const Vector3& right) {
    return {
        left[1] * right[2] - left[2] * right[1],
        left[2] * right[0] - left[0] * right[2],
        left[0] * right[1] - left[1] * right[0],
    };
}

inline Vector3 transformPosition(
    const Matrix4& transform,
    const Vector3& position) {
    return {
        transform[0] * position[0] + transform[4] * position[1]
            + transform[8] * position[2] + transform[12],
        transform[1] * position[0] + transform[5] * position[1]
            + transform[9] * position[2] + transform[13],
        transform[2] * position[0] + transform[6] * position[1]
            + transform[10] * position[2] + transform[14],
    };
}

inline Vector3 normalize(const Vector3& value) {
    const float length = std::sqrt(dot(value, value));
    return {value[0] / length, value[1] / length, value[2] / length};
}

inline float vectorLength(const Vector3& value) {
    return std::sqrt(dot(value, value));
}

inline Matrix4 rotationX(const float radians) {
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return {
        1.0F, 0.0F, 0.0F, 0.0F,
        0.0F, cosine, -sine, 0.0F,
        0.0F, sine, cosine, 0.0F,
        0.0F, 0.0F, 0.0F, 1.0F,
    };
}

inline Matrix4 rotationY(const float radians) {
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return {
        cosine, 0.0F, -sine, 0.0F,
        0.0F, 1.0F, 0.0F, 0.0F,
        sine, 0.0F, cosine, 0.0F,
        0.0F, 0.0F, 0.0F, 1.0F,
    };
}

inline Matrix4 rotationZ(const float radians) {
    const float cosine = std::cos(radians);
    const float sine = std::sin(radians);
    return {
        cosine, -sine, 0.0F, 0.0F,
        sine, cosine, 0.0F, 0.0F,
        0.0F, 0.0F, 1.0F, 0.0F,
        0.0F, 0.0F, 0.0F, 1.0F,
    };
}

inline Matrix4 scale(const float x, const float y, const float z) {
    return {
        x, 0.0F, 0.0F, 0.0F,
        0.0F, y, 0.0F, 0.0F,
        0.0F, 0.0F, z, 0.0F,
        0.0F, 0.0F, 0.0F, 1.0F,
    };
}

inline Matrix4 translation(const float x, const float y, const float z) {
    return {
        1.0F, 0.0F, 0.0F, 0.0F,
        0.0F, 1.0F, 0.0F, 0.0F,
        0.0F, 0.0F, 1.0F, 0.0F,
        x, y, z, 1.0F,
    };
}

inline Matrix4 uniformScale(const float scale) {
    return {
        scale, 0.0F, 0.0F, 0.0F,
        0.0F, scale, 0.0F, 0.0F,
        0.0F, 0.0F, scale, 0.0F,
        0.0F, 0.0F, 0.0F, 1.0F,
    };
}

} // namespace azurerender::internal
