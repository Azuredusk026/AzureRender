#pragma once

#include "render/ViewUniforms.hpp"
#include "render/ReferenceRasterProjection.hpp"
#include "render/PlanarReflectionView.hpp"
#include "render/sky/SkyLayerUniform.hpp"

namespace azurerender::mesh {

struct alignas(16) FaceSdfUniforms {
    std::array<float, 4> faceLightDirection{};
    std::array<float, 4> faceSdfParameters{};
    std::array<float, 4> faceSdfShadowColor{};
};

struct alignas(16) SkyUniforms {
    std::array<float, 4> skyRight{};
    std::array<float, 4> skyUp{};
    std::array<float, 4> skyForward{};
    std::array<float, 4> skyColor{};
    std::array<float, 4> skyParameters{};
};

struct alignas(16) ReflectionUniforms {
    std::array<float, 4> screenReflectionTrace{};
    std::array<float, 4> screenReflectionQuality{};
};

struct alignas(16) SurfaceUniforms {
    std::array<float, 4> renderingParameters{};
    std::array<float, 4> showcaseParameters{};
    std::array<float, 4> qaParameters{};
    std::array<float, 4> unlitGrade{};
    std::array<float, 4> unlitColorGain{};
};

// CPU inputs for static draw reuse. Members are uploaded independently.
// The frame clock is inserted into a copy of ViewUniforms at upload time.
struct FrameUniformValues {
    ViewUniforms view{};
    LightingUniforms lighting{};
    FaceSdfUniforms face{};
    PlanarParameters planar{};
    SkyUniforms sky{};
    ReferenceRasterProjectionParameters referenceCamera{};
    ReflectionUniforms ssr{};
    SurfaceUniforms surface{};
    SkyDetailUniform skyDetail{};
};
} // namespace azurerender::mesh
