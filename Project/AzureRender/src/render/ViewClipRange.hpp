#pragma once

#include "render/RenderSettings.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender {
// The authored distance survives temporary lenses. Compute the range before
// publishing a view so a rejected cascade never changes the active lens.
struct ViewClipRange {
    float nearPlane, farPlane, shadowDistance;

    static ViewClipRange fit(const CameraViewDescriptor& view, float authoredDistance,
                             const ShadowSettings& shadows) {
        const float zNear = view.nearPlane, zFar = view.farPlane;
        if (!std::isfinite(zNear) || !std::isfinite(zFar) || !(zNear > 0 && zFar > zNear) ||
            !std::isfinite(authoredDistance))
            throw std::invalid_argument("Invalid view clip range");
        // The fractional margin rounds back to the near plane for very short ranges.
        const float minimum = std::max(std::nextafter(zNear, zFar), zNear + (zFar - zNear) * .001F);
        const float distance = std::clamp(authoredDistance, minimum, zFar);
        shadows.validate(zNear, distance);
        return {zNear, zFar, distance};
    }

    void apply(RenderSettings& settings) const noexcept {
        settings.cameraNear = nearPlane;
        settings.cameraFar = farPlane;
        settings.shadowDistance = shadowDistance;
    }
};
} // namespace azurerender
