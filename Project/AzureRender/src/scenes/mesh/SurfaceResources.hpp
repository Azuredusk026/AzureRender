#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "render/RenderContext.hpp"
#include "render/GpuTransparentIndexSort.hpp"
#include "render/ReferenceCameraView.hpp"
#include "render/ReferenceRasterFrustum.hpp"
#include "render/SceneInstanceSnapshot.hpp"
#include "render/SceneMultisampling.hpp"
#include "render/SurfaceRadianceCache.hpp"
#include "render/TransparentTopology.hpp"
#include "render/scene_passes/SceneRadianceSelection.hpp"
#include "render/scene_passes/SceneReferenceDepthPass.hpp"
#include "render/scene_passes/SceneSurfaceOverlays.hpp"
#include "scenes/StaticSnapshotReuse.hpp"

namespace azurerender::mesh {

struct SurfaceResources {
    bool referenceCameraPrepared = false, referenceProjectedSurface = false;
    std::optional<PreparedReferenceCameraView> referenceCamera;
    SceneReferenceDepthPass referencePass;
    rhi::GpuImage referenceObjectIdFallback{};
    VkImageView referenceObjectIdFallbackView{};
    std::array<GpuTexture, kMaxFramesInFlight> overlaySceneDepth;
    std::unique_ptr<SceneMultisampling> snapshotMultisampling;
    std::array<GpuTexture, kMaxFramesInFlight> opaqueColor;
    std::array<rhi::GpuImage, kMaxFramesInFlight> overlayDepthAttachments;
    std::array<VkImageView, kMaxFramesInFlight> overlayDepthViews{};
    std::array<VkFramebuffer, kMaxFramesInFlight> overlayDepthFramebuffers{};
    VkRenderPass overlayDepthPass = VK_NULL_HANDLE;
    bool singlePassOpaquePrepared = false;
    bool singlePassOpaqueActive = false;
    VkFormat singlePassNormalFormat = VK_FORMAT_R8G8B8A8_UNORM;
    std::array<GpuTexture, kMaxFramesInFlight> singlePassNormal;
    std::array<GpuTexture, kMaxFramesInFlight> singlePassSsrResponse;
    std::array<GpuTexture, kMaxFramesInFlight> singlePassSsrAmbient;
    VkDescriptorSetLayout opaqueSsrResolveLayout = VK_NULL_HANDLE;
    VkDescriptorPool opaqueSsrResolvePool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kMaxFramesInFlight> opaqueSsrResolveSets{};
    StaticSnapshotReuse<kMaxFramesInFlight> staticDraws;
    bool staticOpaqueDeclared = false;
    std::vector<std::size_t> transparentIndexOffsets;
    bool transparentDrawsPrepared = false;
    std::vector<std::vector<const AssetPrimitive*>> transparentPrimitivesByMesh;
    std::vector<TransparentTopology> transparentTopologies;
    std::unique_ptr<GpuTransparentIndexSort> gpuTransparentSort;
    std::array<std::optional<GpuTransparentIndexSort::Ticket>, kMaxFramesInFlight> gpuTransparentTickets{};
    std::vector<GpuTransparentSortInstance> gpuTransparentInstances;
    bool gpuTransparentAttempted = false;
    std::string gpuTransparentFallback;
    SceneRadianceSelection radianceSelection;
    bool surfaceRadianceCapable = false;
    std::unique_ptr<SurfaceRadianceCache> surfaceRadiance;
    bool opaqueRadianceCapable = false;
    bool opaqueRadianceActive = false;
    std::unique_ptr<OpaqueRadianceCache> opaqueRadiance;
    TransparentTopologyWorkspace transparencyScratch;
    std::shared_ptr<const MaterialOriginInstances> materialOriginInstances;
    std::vector<std::vector<std::uint32_t>> materialOriginNodes;
    std::array<std::optional<bool>, kMaxFramesInFlight> visibilityBound{};
    bool transparentMeshCacheValid = false;
    std::vector<std::size_t> transparentIndexCountByMesh;
    std::vector<rhi::GpuBuffer> oitIndexBuffers;
    SceneSurfaceOverlays surfaceOverlays;
    VkFormat surfaceFormat = VK_FORMAT_R32_SFLOAT;

    static SceneReferenceDepthPass::Demand referenceDemand(const RenderContext&);
    VkRenderPass snapshotPass() const {
        return snapshotMultisampling ? snapshotMultisampling->renderPass()
                                              : overlayDepthPass;
    }
    VkFramebuffer snapshotFramebuffer(std::uint32_t slot) const {
        return snapshotMultisampling ? snapshotMultisampling->framebuffer(slot)
                                              : overlayDepthFramebuffers.at(slot);
    }
    std::uint32_t snapshotColorAttachmentCount() const noexcept {
        return surfaceRadiance ? 6U : (singlePassOpaquePrepared ? 5U : 2U);
    }
};

} // namespace azurerender::mesh
