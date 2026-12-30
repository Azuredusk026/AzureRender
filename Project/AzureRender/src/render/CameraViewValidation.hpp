#pragma once

#include "foundation/LinearMath.hpp"
#include "render/CameraViewDescriptor.hpp"

#include <cmath>
#include <optional>
#include <stdexcept>

namespace azurerender {

// Validation depends only on the lens, its optional calibration and the
// destination aspect. Implementations can validate a request before any
// renderer, feature settings or device resources have been selected.
inline std::optional<PreparedReferenceCameraView> resolveReferenceCamera(const CameraViewDescriptor& camera) {
    if (!camera.referenceCalibration) return std::nullopt;
    const auto& calibration = *camera.referenceCalibration;
    const auto scale = calibration.screenScale;
    if (!std::isfinite(scale) || scale < 1.e-6F || scale > 1.e6F)
        throw std::invalid_argument("Reference camera screen scale must be finite and in [1e-6,1e6]");
    auto view = relocateReferenceCamera(calibration.view, calibration.anchor,
                                        referenceCameraPose(camera.position, camera.target, camera.up));
    if (scale != 1) {
        for (auto& column : view.projection.parameters.columns)
            for (unsigned axis = 0; axis < 2; ++axis) column[axis] *= scale;
        for (auto& jitter : view.projection.parameters.jitter) jitter *= scale;
        if (view.objectVisibility && view.objectVisibility->calibration)
            for (unsigned i = 0; i < 8; ++i)
                view.objectVisibility->calibration->clipToWorld[i] /= scale;
    }
    return PreparedReferenceCameraView(view);
}

inline void validateCameraView(const CameraViewDescriptor& view, float aspect) {
    for (float offset : {view.projectionOffsetX, view.projectionOffsetY})
        if (!std::isfinite(offset) || std::abs(offset) > 2)
            throw std::invalid_argument("Camera projection offsets must be finite and in [-2,2]");
    for (const auto& vector : {view.position, view.target, view.up})
        for (float value : vector)
            if (!std::isfinite(value)) throw std::invalid_argument("Camera pose must be finite");
    const auto forward = internal::subtract(view.target, view.position);
    if (internal::vectorLength(forward) < 1e-6F ||
        internal::vectorLength(internal::cross(forward, view.up)) < 1e-6F)
        throw std::invalid_argument("Camera requires nondegenerate forward and up vectors");
    if (!std::isfinite(aspect) || aspect <= 0 ||
        !std::isfinite(view.fov) || view.fov <= .01F || view.fov >= 3.13F ||
        !std::isfinite(view.orthoHeight) || view.orthoHeight <= .00001F ||
        !std::isfinite(view.nearPlane) || !std::isfinite(view.farPlane) ||
        view.nearPlane <= 0 || view.farPlane <= view.nearPlane)
        throw std::invalid_argument("Invalid camera projection");
    if (view.referenceCalibration) (void)resolveReferenceCamera(view);
}
} // namespace azurerender
