#pragma once
#include "render/SceneInstanceSnapshot.hpp"
#include "render/RenderMath.hpp"
#include "scene/TransformParity.hpp"
namespace azurerender::internal {
inline Matrix4 primitiveGizmoTransform(const RecordingGizmoState &state, std::size_t primitive) {
    if (!state.active || state.selectedPrimitive != static_cast<std::int32_t>(primitive))
        return scale(1.F, 1.F, 1.F);
    constexpr float radians = 3.14159265358979323846F / 180.F;
    return multiply(
        translation(state.translation[0], state.translation[1], state.translation[2]),
        multiply(multiply(rotationX(state.rotation[0] * radians), rotationY(state.rotation[1] * radians)),
                 multiply(rotationZ(state.rotation[2] * radians),
                          scale(state.scale[0], state.scale[1], state.scale[2]))));
}

inline bool primitiveMirroredTransform(const Matrix4 &model, const RecordingGizmoState &gizmo,
                                       std::size_t primitive) {
    const bool gizmoMirrored = gizmo.active &&
                               gizmo.selectedPrimitive == static_cast<std::int32_t>(primitive) &&
                               gizmo.scale[0] * gizmo.scale[1] * gizmo.scale[2] < 0;
    return scene::mirroredTransform(model) != gizmoMirrored;
}

} // namespace azurerender::internal
