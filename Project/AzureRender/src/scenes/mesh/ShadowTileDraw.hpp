#pragma once
#include "render/SceneInstanceSnapshot.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#include "scene/Frustum.hpp"

namespace azurerender::mesh {
// A page is one receiver record. An atlas view is a depth-only draw with
// one projection, viewport and immutable list of caster spans.
struct ShadowTileDraw {
    internal::Matrix4 worldToClip;
    VkOffset2D offset{};
    unsigned side{}, page{};
    bool referenceRaster{};
    std::vector<scene::InstanceSpan> spans;
};

inline std::vector<ShadowTileDraw> shadowTileDraws(const SceneInstanceSnapshot& frame) {
    std::vector<ShadowTileDraw> draws;
    draws.reserve(frame.objectShadowPages.size());
    for (const auto& page : frame.objectShadowPages) {
        const bool cube = local_shadows::point(page);
        const unsigned count = cube ? local_shadows::pointFaces : 1;
        const unsigned side = cube ? local_shadows::pointFaceSize : kObjectShadowTileSize;
        const unsigned x = (page.page % kObjectShadowColumns) * kObjectShadowTileSize;
        const unsigned y = (page.page / kObjectShadowColumns) * kObjectShadowTileSize;
        for (unsigned face = 0; face < count; ++face) {
            ShadowTileDraw draw{};
            draw.worldToClip = cube ? local_shadows::pointFaceMatrix(page, face) : page.worldToClip;
            draw.page = page.page;
            draw.referenceRaster = page.referenceRaster;
            draw.side = side;
            draw.offset = {static_cast<int>(x + face % local_shadows::pointColumns * side),
                           static_cast<int>(y + face / local_shadows::pointColumns * side)};
            if (local_shadows::local(page)) {
                const auto frustum = scene::extractFrustumPlanes(draw.worldToClip);
                for (const auto& instance : frame.instances) {
                    const auto& bounds = instance.worldBounds;
                    if (local_shadows::overlaps(page, bounds.minimum, bounds.maximum) &&
                        (!cube || scene::boundsInsideFrustum(frustum, bounds.minimum, bounds.maximum)))
                        draw.spans.push_back({instance.meshKey, instance.sourceIndex, 1});
                }
            } else {
                draw.spans.push_back({frame.instances.at(page.instanceIndex).meshKey, page.instanceIndex, 1});
            }
            // The atlas pass clears all depth, including empty faces.
            if (!draw.spans.empty()) draws.push_back(std::move(draw));
        }
    }
    return draws;
}
} // namespace azurerender::mesh
