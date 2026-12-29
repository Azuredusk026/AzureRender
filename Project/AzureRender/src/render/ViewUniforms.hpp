#pragma once
#include <array>

namespace azurerender {
// Frame-slot data shared across graphics passes. Each record has its own
// set 0 binding. Dimensions and transforms describe the same sampled view.
struct alignas(16) ViewUniforms {
    std::array<float, 4> cameraPosition{};
    std::array<float, 4> cameraForward{}; // xyz forward, w frame time in seconds
    std::array<float, 4> cameraRight{}; // w is the horizontal sample offset in pixels
    std::array<float, 4> cameraUp{}; // w is the vertical sample offset in pixels
    std::array<float, 4> clipViewport{}; // near, far, pixel width and height
    std::array<float, 16> worldToClip{};
};

struct alignas(16) LightingUniforms {
    std::array<float, 4> clusterGrid{};
    std::array<float, 4> clusterLighting{};
    std::array<float, 4> mainLightDirection{};
    std::array<float, 4> cascadeSplits{};
    std::array<float, 4> cascadeDepthRanges{};
    std::array<float, 4> cascadeWorldDiameters{};
    std::array<float, 4> probeCenter{};
    std::array<float, 4> probeHalfExtents{};
    std::array<float, 4> probeCapture{};
    std::array<float, 4> probeParameters{};
    std::array<float, 4> irradianceOriginSpacing{};
    std::array<float, 4> irradianceDimensionsEnabled{};
    std::array<float, 4> irradianceParameters{};
    std::array<float, 4> nprDirectionBias{};
    std::array<float, 4> nprGainFloor{};
    std::array<float, 4> nprAmbientColor{};
    std::array<float, 4> nprComposition{};
    std::array<float, 4> nprMainRadiance{};
    std::array<float, 4> nprLightingParameters{};
};
} // namespace azurerender
