#pragma once
#include "render/SceneInstanceSnapshot.hpp"
#include "scenes/mesh/MeshRecording.hpp"
#include "render/scene_passes/SceneSurfaceOverlays.hpp"
#include "render/scene_passes/SceneOcclusionPass.hpp"

namespace azurerender {
namespace mesh {
struct MeshInventory;
struct MeshMaterialResources;
struct SurfaceResources;
}
class OutlineAndPostFeature;
struct ViewFogResources;

class MeshDrawEncoder final {
public:
    MeshDrawEncoder(const mesh::MeshInventory& inventory, const mesh::MeshMaterialResources& bindings,
                    const mesh::SurfaceResources& surface, const std::unique_ptr<ViewFogResources>& fog,
                    const SceneOcclusionPass& occlusion, OutlineAndPostFeature& outline)
        : inventory_(inventory), bindings_(bindings), surface_(surface), fog_(fog), occlusion_(occlusion),
          outlineFeature_(outline) {}
    void recordOverlayDepth(const mesh::MeshRecording& context, const SceneInstanceSnapshot& snapshot,
                            rhi::ICommandRecorder& commands);
    enum class DepthCoverageMode {
        SnapshotDepth,
        SnapshotColor,
        SnapshotPrefill,
        MainPrefill,
        RadianceValidation,
        ReferenceDepth,
        OutputDepth
    };
    void recordDepthCoverage(const mesh::MeshRecording& context, const SceneInstanceSnapshot& snapshot,
                             rhi::ICommandRecorder& commands, DepthCoverageMode mode,
                             SceneSubmissionCounters* counters = nullptr);
    enum class MainStage { All, Opaque, Transparent };
    void recordMainDraws(const mesh::MeshRecording& context, MainStage stage, const SceneInstanceSnapshot& snapshot,
                         std::size_t firstTransparent, std::size_t transparentCount,
                         rhi::ICommandRecorder& commands, SceneSubmissionCounters* counters,
                         bool projectedHistoryLayer = false);
    rhi::RenderPassBeginDesc mainPassDescription(const mesh::MeshRecording& context, bool singlePass) const;
    bool mainDepthSplitActive(const mesh::MeshRecording&, bool singlePass) const;

private:
    const mesh::MeshInventory& inventory_;
    const mesh::MeshMaterialResources& bindings_;
    const mesh::SurfaceResources& surface_;
    const std::unique_ptr<ViewFogResources>& fog_;
    const SceneOcclusionPass& occlusion_;
    OutlineAndPostFeature& outlineFeature_;
    void recordSurfaceOverlays(const SceneInstanceSnapshot& snapshot, rhi::ICommandRecorder& commands,
                               SceneSurfaceOverlays::Target target, SceneSubmissionCounters* counters = nullptr);
    void drawPrimitive(rhi::ICommandRecorder& commands, const LoadedAsset& mesh, const AssetPrimitive& primitive,
                       const std::uint32_t firstIndexOffset, std::uint32_t instanceCount,
                       std::uint32_t firstInstance, std::uint32_t textureBase, std::size_t globalMaterialBase,
                       SceneSubmissionCounters* counters, const SceneInstanceSnapshot& snapshot,
                       bool snapshotSurfaceOverlay = false, bool allowConservative = false,
                       bool projectedHistoryLayer = false);
    void recordSinglePassOpaqueResolve(const mesh::MeshRecording& context, const SceneInstanceSnapshot& snapshot,
                                       rhi::ICommandRecorder& commands, SceneSubmissionCounters* counters);
    void recordOrderedStencil(const SceneInstanceSnapshot&, rhi::ICommandRecorder&, SceneSubmissionCounters*,
                              bool early);

    SceneOcclusionPass::Attachments occlusionAttachments(const mesh::MeshRecording&, bool singlePass) const;
    std::uint32_t materialOriginFirstInstance(const AssetMaterial& material, const SceneInstanceSnapshot& snapshot,
                                              std::uint32_t first, std::uint32_t count) const;
    VkPipeline hairIntegralPipeline(const AssetMaterial&, bool mirrored, bool snapshot,
                                    VkSampleCountFlagBits samples) const;
};
} // namespace azurerender
