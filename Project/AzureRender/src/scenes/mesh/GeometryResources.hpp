#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "render/GpuCullingResources.hpp"
#include "render/RenderMath.hpp"
#include "render/MorphGpuData.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "render/SceneFrameData.hpp"
#include "render/StaticSkinningOutputCache.hpp"
#include "render/scene_passes/SceneOcclusionPass.hpp"
#include "render/scene_passes/SceneMotionPass.hpp"
#include "scene/RenderBatching.hpp"
#include <mutex>

namespace azurerender::mesh {

struct SkinningOutputTicket {
    std::uint32_t slot = 0;
    std::uint64_t generation = 0;
};
struct SkinningDispatch {
    std::uint32_t meshKey;
    SkinningPushConstants parameters;
};
struct InstancePose {
    std::shared_ptr<const AssetPose> pose;
    std::uint32_t meshKey = 0, jointBase = 0, vertexBase = 0;
    std::array<float, 2> morph{};
    std::uint32_t morphWeightBase = 0;
};
struct CachedMeshFrameInfo {
    scene::AxisAlignedBounds staticBounds{};
    float displacementMargin = 0.0F;
    float worldDisplacementMargin = 0.0F;
    bool hasFaceSdf = false;
    bool hasFaceFrame = false;
};

struct GeometryResources {
    std::array<std::unique_ptr<GpuCullingResources>, kMaxFramesInFlight> gpuCullingFrames;
    std::array<std::size_t, kMaxFramesInFlight> gpuCullingCapacities{};
    std::vector<std::size_t> indirectInstanceOffsets;
    std::vector<internal::Matrix4> conservativeClipMatrices;
    SceneMotionPass motion;
    SceneOcclusionPass occlusion;
    bool gpuCullingEnabled = false;
    bool visibilityPrototype = false;
    std::vector<CachedMeshFrameInfo> cachedMeshFrameInfo;
    std::array<float, 2> cachedStaticMorphWeights{0.0F, 0.0F};
    std::vector<std::size_t> cachedNodeMeshKeys;
    std::vector<std::size_t> cachedNodeOrder;
    std::vector<std::uint8_t> cachedNodeVisibility;
    bool cachedNodeLayoutValid = false;
    std::vector<rhi::GpuBuffer> jointBuffers;
    rhi::GpuBuffer morphTargetBuffer;
    std::array<rhi::GpuBuffer, kMaxFramesInFlight> morphWeightBuffers{};
    std::vector<MorphGpuMesh> morphGpuMeshes;
    std::vector<rhi::GpuBuffer> instanceBuffers;
    std::uint32_t instanceCapacity = 0;
    std::uint32_t qaInstanceCount = 1;
    std::vector<rhi::GpuBuffer> skinnedVertexBuffers;
    std::array<StaticSkinningOutputCache, kMaxFramesInFlight> staticSkinningOutputs;
    SkinningOutputTicket outputTicket{};
    std::mutex recordedMutex;
    std::vector<SkinningOutputTicket> recordedSkinningOutputs;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> descriptorSets;
    // Per-frame scene instances and the frustum-culled visible subset. The
    // default asset scene contributes one instance; the draw loops consume
    // the visible list.
    std::vector<scene::SceneInstance> sceneInstances;
    std::vector<const scene::SceneInstance*> visibleInstances;
    std::vector<InstancePose> instancePoses;
    std::vector<std::vector<float>> nodeOpacities;
    std::size_t bindPoseCachedCopies = 0, bindPoseSharedInstances = 0;
    std::vector<SkinningDispatch> dispatches;
    std::vector<NodeAnimationFrame> animationFrames;
    std::uint32_t jointCapacity = 0, vertexCapacity = 0;
    std::vector<scene::InstanceSpan> visibleSpansByMeshKey;
    scene::FrustumPlanes viewFrustum;
    bool cullingEnabled = true;
    std::shared_ptr<const SceneInstanceSnapshot> snapshot;
};

} // namespace azurerender::mesh
