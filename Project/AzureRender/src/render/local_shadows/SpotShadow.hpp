#pragma once
#include "render/local_shadows/PointShadow.hpp"

namespace azurerender::local_shadows {
// Signed sphere radius in receiverSampling.w selects the projection.
// Orthographic object records retain zero.
inline bool spot(const ObjectShadowPage& page) { return page.gpu.receiverSampling[3] > 0.F; }

inline bool overlaps(const ObjectShadowPage& page, const internal::Vector3& lo,
                     const internal::Vector3& hi) {
    const auto& sphere = page.gpu.receiverSampling;
    float d2 = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const float d = std::max({lo[i] - sphere[i], sphere[i] - hi[i], 0.F});
        d2 += d * d;
    }
    return d2 <= sphere[3] * sphere[3];
}

inline ObjectShadowPage projection(const RenderLight& light, const ecs::ObjectShadowComponent& cfg,
                                   unsigned tile) {
    using namespace internal;
    const float range = light.radius;
    const float halfAngle = light.shape.outerCone;
    cfg.validate();
    light.shape.validate();
    if (tile >= kObjectShadowCapacity || !cfg.enabled || light.shape.type != LightKind::Spot ||
        !std::isfinite(range) || range <= 0.F || halfAngle >= 1.5707F)
        throw std::invalid_argument("Invalid spotlight shadow frustum or atlas page");
    const Vector3 center{light.position[0], light.position[1], light.position[2]};
    const auto forward = normalize(light.shape.direction);
    const Vector3 up = std::abs(forward[1]) > .99F ? Vector3{0,0,1} : Vector3{0,1,0};
    const auto right = normalize(cross(up,forward));
    const float scale = 1.F / std::tan(halfAngle);
    // Forward D16. The default follows the light range to bound relative precision.
    const float near = nearDistance(cfg.localNear, range, range / 32.F);
    const float z = range / (range - near);
    const Vector3 rows[] = {scaleVector(right,scale),scaleVector(cross(forward,right),scale),
                            scaleVector(forward,z),forward};
    ObjectShadowPage page{};
    page.page = tile;
    auto& clip = page.worldToClip;
    for (unsigned r = 0; r < 4; ++r) {
        for (unsigned c = 0; c < 3; ++c) clip[c*4+r] = rows[r][c];
        clip[12+r] = -dot(rows[r],center);
    }
    clip[14] -= z * near;
    for (float value : clip)
        if (!std::isfinite(value)) throw std::invalid_argument("Spotlight shadow projection overflow");
    auto& gpu = page.gpu;
    gpu.worldToUnitShadow = clip;
    for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 2; ++r)
            gpu.worldToUnitShadow[c*4+r] = .5F * (clip[c*4+r] + clip[c*4+3]);
    gpu.receiverSampling = {center[0],center[1],center[2],range};
    gpu.biasAndFilter = {cfg.normalBias,cfg.lightBias,cfg.filterRadiusX,cfg.filterRadiusY};
    gpu.atlasRect = {float(tile%kObjectShadowColumns)/kObjectShadowColumns,
                     float(tile/kObjectShadowColumns)/kObjectShadowRows,
                     1.F/kObjectShadowColumns,1.F/kObjectShadowRows};
    return page;
}

// Existing object pages retain their record indices. The low two bits of
// receiverMask remain the surface and character receiver flags.
inline void append(std::vector<ObjectShadowPage>& pages, const RenderLight& light,
                   const ecs::ObjectShadowComponent& cfg, RenderLightGpu& gpu) {
    std::array<bool,kObjectShadowCapacity> used{};
    for (const auto& p : pages) used.at(p.page) = true;
    unsigned tile = cfg.atlasPage;
    if (tile == kObjectShadowCapacity)
        tile = static_cast<unsigned>(std::find(used.begin(),used.end(),false)-used.begin());
    if (tile >= kObjectShadowCapacity || used[tile])
        throw std::invalid_argument("Local shadow atlas full or duplicate tile");
    pages.push_back(light.shape.type == LightKind::Point ? pointProjection(light, cfg, tile)
                                                         : projection(light, cfg, tile));
    gpu.boxParameters[3] = static_cast<float>((static_cast<unsigned>(gpu.boxParameters[3]) & 3U)
                                             | (static_cast<unsigned>(pages.size()) << 2));
}
}  // namespace azurerender::local_shadows
