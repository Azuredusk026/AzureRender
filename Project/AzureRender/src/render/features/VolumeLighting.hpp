#pragma once

#include "render/RenderGraphBlackboard.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "render/CameraProjection.hpp"

#include <array>
#include <optional>

namespace azurerender {

// Immutable view of the light budget and shadow pages actually used by
// surface lighting. Views are borrowed only while declaring this frame.
struct VolumeLighting {
    using Vec4 = std::array<float,4>;
    struct Sun {
        FeatureImageBinding atlas;
        internal::Vector3 direction;
        std::array<internal::Matrix4,4> projections;
        Vec4 splits;
    };
    struct Spot {
        Vec4 positionRadius, directionOuter, colorIntensity, cone;
        std::array<Vec4,3> box;
        Vec4 boxParameters;
        std::optional<FeatureImageBinding> atlas;
        internal::Matrix4 worldToUnit{};
        Vec4 tile{};
        float bias{};
    };
    std::optional<Sun> sun;
    std::optional<Spot> spot;
};

inline constexpr RenderGraphKey<bool> requestVolumeLighting{"volume.request-lights"};
inline constexpr RenderGraphKey<VolumeLighting> volumeLighting{"volume.lights"};

// Multiple receivers can share the same light snapshot in one view.
inline void requireVolumeLighting(RenderGraphBlackboard& board) {
    if (!board.find(requestVolumeLighting)) board.publish(requestVolumeLighting, true);
}
} // namespace azurerender
