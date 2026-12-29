#pragma once
#include "render/ObjectShadow.hpp"
#include "render/ReferenceRasterProjection.hpp"

namespace azurerender {
struct alignas(16) SceneReferenceObjectShadowRasterParameters {
    ReferenceRasterProjectionParameters raster;
    std::array<float, 4> absoluteOrigin{};
};
static_assert(sizeof(SceneReferenceObjectShadowRasterParameters) == 128);
using SceneReferenceObjectShadowRasterArray =
    std::array<SceneReferenceObjectShadowRasterParameters, kObjectShadowCapacity>;
} // namespace azurerender
