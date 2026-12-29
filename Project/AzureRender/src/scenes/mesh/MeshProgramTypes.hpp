#pragma once

#include "assets/GltfLoader.hpp"
#include "render/ClusteredLightGrid.hpp"
#include "render/SceneInstanceGpuData.hpp"
#include "render/SkinningBatch.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "scene/Frustum.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace azurerender::mesh {

inline constexpr std::size_t kMaxFramesInFlight = 2;
inline constexpr std::uint32_t kClusterGridX = 16;
inline constexpr std::uint32_t kClusterGridY = 9;
inline constexpr std::uint32_t kClusterGridZ = 24;
inline constexpr std::uint32_t kMaxSceneLights = 128;
inline constexpr std::uint32_t kShadowCascadeCount = 4;
inline constexpr VkDeviceSize kMaxClusterLightIndices = static_cast<VkDeviceSize>(kClusterGridX) * kClusterGridY *
                                                        kClusterGridZ * kMaxSceneLights *
                                                        ClusteredLightGrid::kReceiverRangeCount;
inline constexpr std::uint32_t kEnvironmentMipLevels = 7;
inline constexpr std::uint32_t kIblPrefilterSamples = 32;
// Indexed textures start with environment and toon ramp. Depth images
// use an independent binding with a shared filtering sampler.
inline constexpr std::uint32_t kTextureBindingLayoutVersion = 1;
inline constexpr std::uint32_t kSharedTextureSlots = SceneMaterialTable::sharedSlots;
inline constexpr std::uint32_t kMaterialTextureSlots = SceneMaterialTable::materialSlots;

struct GpuTexture {
    rhi::GpuImage image;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
};

struct IblPrefilterPushConstants {
    float roughness = 0.0F;
    std::uint32_t sampleCount = kIblPrefilterSamples;
};
static_assert(sizeof(IblPrefilterPushConstants) == 8);

struct MorphPushConstants {
    // Projected mesh programs consume word one as output-pixel sampling
    // scale. Their morph weights come from the instance records.
    std::array<float, 2> weights{{0.0F, 0.0F}};
    // Bindless mode: the draw's first material slot in the global texture
    // array. Ignored by the fixed-table shaders.
    std::uint32_t textureBaseIndex = 0;
    float nodeOpacity = 1.0F;
    std::array<float, 16> gizmoTransform{
        1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F,
    };
};
static_assert(sizeof(MorphPushConstants) == 80);
static_assert(offsetof(MorphPushConstants, nodeOpacity) == 12);
static_assert(offsetof(MorphPushConstants, gizmoTransform) == 16);
// Per-instance transforms uploaded to the instance storage buffer. The
// host computes them with the same matrix helpers as the single-model
// path, so one instance reproduces the original values bit for bit.
using InstanceGpuData = SceneInstanceGpuData;
static_assert(sizeof(InstanceGpuData) == 496);

using SkinningPushConstants = SkinningBatch;

} // namespace azurerender::mesh
