#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include "render/CameraProjection.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "scene/WaterMediumComponent.hpp"

namespace azurerender::water {

// Reflected in medium.glsl. Separated from per-view binding handles so
// the shaders read the same physical light before applying effect gains.
struct LightBlock {
    using Vec4 = std::array<float, 4>;
    Vec4 direction, irradiance, planet, forward, splits;
    std::array<internal::Matrix4, 4> cascades;
    Vec4 positionRadius, axis, energy, cone;
    std::array<Vec4, 3> box;
    Vec4 boxParameters;
    internal::Matrix4 worldToUnit;
    Vec4 tile, filters;
};
static_assert(sizeof(LightBlock) == 35 * 16);

// Pointers borrow the blackboard for pass declaration only.
struct Lighting {
    const FeatureImageBinding *spot{}, *sun{}, *cloud{}, *air{};
    LightBlock block{};
    bool missingShadow{};
    bool scatter{};

    static Lighting read(const RenderGraphBlackboard&, const CameraViewDescriptor&, const WaterMediumComponent&);
    void bind(FeatureBindings&, unsigned slot, const FeatureImageBinding& fallback,
              const FeatureImageBinding* flux, const FeatureSampler& point, const FeatureSampler& linear) const;
    void use(RenderGraph&, RenderGraph::PassId, const FeatureImageBinding* flux, RenderGraphUsage) const;
};
} // namespace azurerender::water
