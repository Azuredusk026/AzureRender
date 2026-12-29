#include "render/scene_passes/ScenePipelineResources.hpp"

#include <type_traits>

namespace azurerender {
namespace {
void retire(rhi::IRhi& backend, VkPipeline& handle) noexcept {
    if (handle) backend.destroyPipeline(std::exchange(handle, VK_NULL_HANDLE));
}

template<class T, std::size_t N>
void retire(rhi::IRhi& backend, std::array<T, N>& family) noexcept {
    for (auto& item : family) retire(backend, item);
}
} // namespace

void ScenePipelineResources::release(rhi::IRhi& backend, View& view) noexcept {
    static_assert(std::is_nothrow_move_assignable_v<View>);
    auto& surface = view.surfaces;
    retire(backend, surface.unlitEarly);
    for (auto& group : surface.ordered) retire(backend, group.facing);
    surface.ordered.clear();
    retire(backend, surface.history);
    retire(backend, surface.opaque);
    retire(backend, surface.blend);
    retire(backend, surface.vertexColorBlend);
    retire(backend, surface.additive);
    retire(backend, surface.vertexColorAdditive);
    retire(backend, surface.multiply);
    retire(backend, surface.multiplyDepth);
    retire(backend, surface.tint);

    auto& depth = view.depth;
    retire(backend, depth.reference);
    retire(backend, depth.visibility);
    retire(backend, depth.outline);
    retire(backend, depth.overlay);
    retire(backend, depth.snapshotOnly);
    retire(backend, depth.snapshotCoverage);
    retire(backend, depth.snapshotPrefill);
    retire(backend, depth.mainPrefill);
    retire(backend, depth.snapshotCovered);
    retire(backend, depth.mainCovered);

    auto& outline = view.outline;
    retire(backend, outline.normal);
    retire(backend, outline.mirrored);
    retire(backend, outline.depth);
    retire(backend, outline.depthMirrored);
    retire(backend, outline.mask);
    retire(backend, outline.maskMirrored);
    retire(backend, outline.maskDoubleSided);
    retire(backend, outline.maskCoverage);
    retire(backend, outline.coverage);
    retire(backend, outline.depthCoverage);
    retire(backend, outline.resolvedColor);
    retire(backend, outline.resolvedCoverage);

    auto& shadows = view.shadows;
    retire(backend, shadows.shaded);
    retire(backend, shadows.depth);
    retire(backend, shadows.coverage);
    retire(backend, shadows.object);
    retire(backend, shadows.objectDepth);
    retire(backend, shadows.objectCoverage);
    retire(backend, view.background);
    retire(backend, view.snapshotBackground);
    retire(backend, view.materialSky);
    retire(backend, view.snapshotSky);
    retire(backend, view.resolve);
    if (view.resolveLayout) backend.destroyPipelineLayout(std::exchange(view.resolveLayout, VK_NULL_HANDLE));
    if (view.layout) backend.destroyPipelineLayout(std::exchange(view.layout, VK_NULL_HANDLE));
}

void ScenePipelineResources::reset() noexcept {
    if (backend_) release(*std::exchange(backend_, nullptr), view_);
}
} // namespace azurerender
