#pragma once
#include "render/ObjectShadow.hpp"
#include "render/LightBuffer.hpp"

namespace azurerender::local_shadows {
// A local light consumes one logical page, independent of the number of
// views needed for rasterization. Point faces form a 3 x 2 grid in it.
inline constexpr unsigned pointColumns = 3;
inline constexpr unsigned pointFaces = 6;
inline constexpr unsigned pointFaceSize = kObjectShadowTileSize / pointColumns;
inline bool point(const ObjectShadowPage& page) {
    return page.gpu.receiverSampling[3] < 0.F;
}
inline bool local(const ObjectShadowPage& page) {
    return page.gpu.receiverSampling[3] != 0.F;
}

// Zero preserves the adaptive defaults of each projection.
inline float nearDistance(float authored, float range, float fallback) {
    const float distance = authored > 0.F ? authored : fallback;
    if (!(distance > 0.F && distance < range))
        throw std::invalid_argument("Local shadow near plane must lie inside the light range");
    return distance;
}

struct FaceBasis {
    internal::Vector3 right, up, forward;
};

// Inverse of pointFaceVector in local_light_shadow.glsl. Each axis uses
// the positive face first, then the negative face.
inline constexpr std::array<FaceBasis, pointFaces> pointBasis{{{{0, 0, -1}, {0, 1, 0}, {1, 0, 0}},
                                                               {{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}},
                                                               {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}},
                                                               {{1, 0, 0}, {0, 0, 1}, {0, -1, 0}},
                                                               {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
                                                               {{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}}}};

inline internal::Matrix4 pointFaceMatrix(const ObjectShadowPage& page, unsigned index) {
    if (!point(page)) throw std::invalid_argument("Expected a point light page");
    const auto& basis = pointBasis.at(index);
    const auto& origin = page.gpu.receiverSampling;
    const internal::Vector3 center{origin[0], origin[1], origin[2]};
    internal::Matrix4 transform{};
    for (unsigned axis = 0; axis < 3; ++axis) {
        transform[axis * 4] = basis.right[axis];
        transform[axis * 4 + 1] = basis.up[axis];
        transform[axis * 4 + 2] = basis.forward[axis];
    }
    transform[12] = -internal::dot(center, basis.right);
    transform[13] = -internal::dot(center, basis.up);
    transform[14] = -internal::dot(center, basis.forward);
    transform[15] = 1.F;
    return internal::multiply(page.worldToClip, transform);
}

inline ObjectShadowPage pointProjection(const RenderLight& light, const ecs::ObjectShadowComponent& cfg,
                                        unsigned tile) {
    cfg.validate();
    light.shape.validate();
    const float range = light.radius;
    if (!cfg.enabled || tile >= kObjectShadowCapacity || light.shape.type != LightKind::Point ||
        !std::isfinite(range) || range <= 0.F)
        throw std::invalid_argument("Invalid point light shadow sphere or atlas page");
    const auto& p = light.position;
    for (unsigned i = 0; i < 3; ++i)
        if (!std::isfinite(p[i])) throw std::invalid_argument("Invalid point light position");

    ObjectShadowPage page{};
    page.page = tile;
    // One texel of guard on every face. Expand the frustum by the PCF
    // footprint as well so either adjacent view can resolve a seam.
    const float padding = 1.5F + std::max(cfg.filterRadiusX, cfg.filterRadiusY);
    const float scale = 1.F - (2.F * padding) / static_cast<float>(pointFaceSize);
    const float nearPlane = nearDistance(cfg.localNear, range, range / 128.F);
    const float z = range / (range - nearPlane);
    if (!(scale > 0.F && nearPlane > 0.F && std::isfinite(z * nearPlane)))
        throw std::invalid_argument("Invalid point shadow near plane or filter size");
    // This perspective acts on a positive-Z face vector in both passes.
    auto& clip = page.worldToClip;
    clip[0] = clip[5] = scale;
    clip[10] = z;
    clip[11] = 1.F;
    clip[14] = -nearPlane * z;
    auto& gpu = page.gpu;
    gpu.worldToUnitShadow = clip;
    gpu.worldToUnitShadow[0] = gpu.worldToUnitShadow[5] = scale * .5F;
    gpu.worldToUnitShadow[8] = gpu.worldToUnitShadow[9] = .5F;
    gpu.receiverSampling = {p[0], p[1], p[2], -range};
    gpu.biasAndFilter = {cfg.normalBias, cfg.lightBias, cfg.filterRadiusX, cfg.filterRadiusY};
    gpu.atlasRect = {float(tile % kObjectShadowColumns) / kObjectShadowColumns,
                     float(tile / kObjectShadowColumns) / kObjectShadowRows, 1.F / kObjectShadowColumns,
                     1.F / kObjectShadowRows};
    return page;
}
} // namespace azurerender::local_shadows
