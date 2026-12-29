#pragma once

#include "render/ReferenceRasterProjection.hpp"
#include "render/PlanarReflectionView.hpp"
#include "render/sky/SkyLayerUniform.hpp"
#include <array>
#include <cstddef>

namespace azurerender::mesh {

struct UniformBufferObject {
    std::array<float, 4> cameraPosition{};
    std::array<float, 4> cameraForward{};
    std::array<float, 4> clusterGrid{};
    std::array<float, 4> clusterDepth{};
    std::array<float, 4> clusterLighting{};
    std::array<float, 4> cascadeSplits{};
    std::array<float, 4> renderingParameters{};
    std::array<float, 4> showcaseParameters{};
    std::array<float, 4> qaParameters{};
    std::array<float, 4> faceLightDirection{};
    std::array<float, 4> faceSdfParameters{};
    std::array<float, 4> faceSdfShadowColor{};
    std::array<float, 4> mainLightDirection{};
    std::array<float, 4> cascadeDepthRanges{};
    std::array<float, 4> skyRight{}, skyUp{}, skyForward{}, skyColor{}, skyParameters{};
    std::array<float, 4> probeCenter{}, probeHalfExtents{}, probeCapture{}, probeParameters{};
    std::array<float, 4> irradianceOriginSpacing{}, irradianceDimensionsEnabled{}, irradianceParameters{};
    // xyz: view basis; w: current shading jitter in output pixels, X/Y.
    std::array<float, 4> cameraRight{}, cameraUp{};
    std::array<float, 16> screenReflectionWorldToClip{};
    std::array<float, 4> screenReflectionTrace{}, screenReflectionQuality{};
    std::array<float, 4> nprDirectionBias{}, nprGainFloor{}, nprAmbientColor{}, nprComposition{}, nprMainRadiance{},
        nprLightingParameters{};
    std::array<float, 4> cascadeWorldDiameters{};
    std::array<float, 4> unlitTimeExposure{}, unlitColorGain{};
    ReferenceRasterProjectionParameters referenceCamera;
    PlanarParameters planar;
    SkyDetailUniform skyDetail;
};
static_assert(offsetof(UniformBufferObject, planar) == 50 * 16);
static_assert(offsetof(UniformBufferObject, skyDetail) == 55 * 16);
static_assert(sizeof(UniformBufferObject) == 55 * 16 + sizeof(SkyDetailUniform));
static_assert(offsetof(UniformBufferObject, referenceCamera) == 43 * 16);
static_assert(offsetof(UniformBufferObject, referenceCamera) +
                  offsetof(ReferenceRasterProjectionParameters, control) ==
              48 * 16);
static_assert(offsetof(UniformBufferObject, unlitTimeExposure) == 41 * 16);
static_assert(offsetof(UniformBufferObject, unlitColorGain) == 42 * 16);
static_assert(offsetof(UniformBufferObject, cascadeWorldDiameters) == 40 * 16);
static_assert(offsetof(UniformBufferObject, nprDirectionBias) == 34 * 16);
static_assert(offsetof(UniformBufferObject, nprLightingParameters) == 39 * 16);
static_assert(offsetof(UniformBufferObject, screenReflectionWorldToClip) == 28 * 16);
static_assert(offsetof(UniformBufferObject, screenReflectionTrace) == 32 * 16);
static_assert(offsetof(UniformBufferObject, screenReflectionQuality) == 33 * 16);
static_assert(offsetof(UniformBufferObject, cameraRight) == 26 * 16);
static_assert(offsetof(UniformBufferObject, cameraUp) == 27 * 16);

} // namespace azurerender::mesh
