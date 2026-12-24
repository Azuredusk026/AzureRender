#pragma once

#include "render/RenderGraphBlackboard.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "scene/WaterMediumComponent.hpp"

namespace azurerender::water {

// The medium requests a second target during OpaqueScene. Only the ocean
// owning the visible depth writes it. The clear value denotes no crossing.
inline constexpr RenderGraphKey<WaterMediumComponent> interfaceOptics{"water.interface-optics"};
inline constexpr VkFormat interfaceFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
inline constexpr RenderGraphKey<FeatureImageBinding> firstCrossing{"water.first-crossing"};
inline constexpr RenderGraphKey<FeatureImageBinding> lensSide{"water.lens-side"};

} // namespace azurerender::water
