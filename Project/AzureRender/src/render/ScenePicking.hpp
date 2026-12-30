#pragma once

#include "assets/AssetDeformation.hpp"
#include "render/CameraProjection.hpp"
#include "render/SceneRendererCapabilities.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>

namespace azurerender {
struct SceneHit {
    std::size_t index;
    float distance;
};

namespace picking {
// The first hit wins ties, including shared edges. An incomplete final
// triangle has no surface. Hits behind the camera are never selectable.
template<class Position>
void trace(const CameraPickRay& ray, const LoadedAsset& mesh, std::size_t first, std::size_t count,
           std::size_t index, const Position& position, std::optional<SceneHit>& hit) {
    if (first > mesh.indices.size() || count > mesh.indices.size() - first) return;
    const auto end = first + count;
    for (auto i = first; end - i >= 3; i += 3) {
        const auto a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
        if (a >= mesh.vertices.size() || b >= mesh.vertices.size() || c >= mesh.vertices.size()) continue;
        const auto d = internal::rayTriangleDistance(ray.origin, ray.direction, position(a), position(b), position(c));
        if (d > 0 && d < (hit ? hit->distance : std::numeric_limits<float>::max())) hit = SceneHit{index, d};
    }
}
} // namespace picking

// Selection and placement query the same posed geometry for every instance.
inline std::optional<SceneHit> closestPickable(const RendererSceneState& scene, const CameraPickRay& ray) {
    std::optional<SceneHit> hit;
    for (std::size_t i = 0; i < scene.pickables.size(); ++i) {
        const auto& instance = scene.pickables[i];
        if (!instance.asset) continue;
        const auto& mesh = *instance.asset;
        picking::trace(ray, mesh, 0, mesh.indices.size(), i, [&](std::size_t vertex) {
            return internal::transformPosition(instance.model,
                deformedVertexPosition(mesh, vertex, instance.pose, instance.morph));
        }, hit);
    }
    return hit;
}

// The single-asset inspector exposes raw primitive ranges in model space.
inline std::optional<SceneHit> closestPrimitive(const RendererSceneState& scene, const CameraPickRay& ray) {
    if (!scene.asset || !scene.modelMatrix) return {};
    const auto& mesh = *scene.asset;
    internal::Matrix4 model{};
    std::copy_n(scene.modelMatrix, model.size(), model.begin());
    std::optional<SceneHit> hit;
    for (std::size_t i = 0; i < mesh.primitives.size(); ++i) {
        const auto& range = mesh.primitives[i];
        picking::trace(ray, mesh, range.firstIndex, range.indexCount, i, [&](std::size_t vertex) {
            return internal::transformPosition(model, mesh.vertices[vertex].position);
        }, hit);
    }
    return hit;
}
} // namespace azurerender
