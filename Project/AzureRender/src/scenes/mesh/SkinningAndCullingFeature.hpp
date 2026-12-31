#pragma once
#include "scenes/mesh/MeshGraphData.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "render/RenderContext.hpp"

namespace azurerender {
namespace mesh {
struct MeshViewData;
struct MeshInventory;
struct MeshMaterialResources;
struct SurfaceResources;
struct ShadowResources;
struct OutlineResources;
}

class SkinningAndCullingFeature final : public IExecutableRenderFeature {
public:
    SkinningAndCullingFeature(const RenderDeviceContext& device, mesh::MeshViewData& view,
                              const mesh::MeshInventory& inventory, mesh::MeshMaterialResources& bindings,
                              mesh::GeometryResources& skin, mesh::SurfaceResources& surface,
                              mesh::ShadowResources& shadows, const mesh::OutlineResources& outline)
        : device_(device), view_(view), inventory_(inventory), bindings_(bindings), skin_(skin), surface_(surface),
          shadows_(shadows), outline_(outline) {}
    std::string_view name() const noexcept override { return "skinning-culling"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::ComputePrepass; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == RenderFeatureStage::ComputePrepass ||
               (phase == RenderFeatureStage::OpaqueScene && skin_.motion.enabled());
    }
    RenderPassEvent passEvent(RenderFeatureStage phase) const noexcept override {
        return phase == RenderFeatureStage::ComputePrepass ? RenderPassEvent::ComputePrepass
                                                           : RenderPassEvent::AfterGbuffer;
    }
    void declareStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&, const RenderContext&,
                            RenderGraphBlackboard&) override;
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    // Separate load budget after the joint and vertex capacities are known.
    void buildDeformationResources();
    // Object-shadow page assignment needs the instance transforms before pose culling.
    void buildInstances();
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard&) override;
    MeshDepthCommands declareHierarchy(RenderGraph&, const SceneGraphResources&, const CharacterGeometryBindings&,
                                       const rhi::RenderPassBeginDesc&,
                                       std::function<void(rhi::ICommandRecorder&)>);
    void declareMotionInputs(RenderGraph&, RenderGraph::PassId, const RenderContext&,
                             const CharacterGeometryBindings&, std::optional<CharacterResource>) const;
    void initializeMotion(const RenderContext&, MotionVectorTarget*);
    void prepareMotion();
    void prepareTemporalFrame(const SceneFrameData&);
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override;
    void detach(const RenderContext&) noexcept override;

private:
    void declareMotionOutput(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                             const CharacterGeometryBindings&, std::optional<CharacterResource> mask);
    const RenderDeviceContext& device_;
    mesh::MeshViewData& view_;
    const mesh::MeshInventory& inventory_;
    mesh::MeshMaterialResources& bindings_;
    mesh::GeometryResources& skin_;
    mesh::SurfaceResources& surface_;
    mesh::ShadowResources& shadows_;
    const mesh::OutlineResources& outline_;
    void createJointBuffers();
    void uploadInstances();
    void recordComputeSkinningMesh(std::uint32_t slot, std::uint32_t meshKey, rhi::ICommandRecorder&,
                                   const std::vector<mesh::SkinningDispatch>&);
    void ensureInstanceCapacity();
    void prepareInstancePoses(const SceneFrameData& frame);
    std::array<float, 4> instanceFaceLight(const LoadedAsset& mesh, const AssetPose& pose,
                                           const internal::Matrix4& model) const;
    internal::Matrix4 instanceFaceFrame(const LoadedAsset& mesh, const AssetPose& pose,
                                        const internal::Matrix4& model) const;

    void ensureCachedMeshFrameInfo(const std::array<float, 2>& morphWeights);
    void noteSkinningOutputRecorded(mesh::SkinningOutputTicket ticket);
    std::optional<CharacterResource> declareCulling(RenderGraph&, const RenderContext&,
                                                    const SceneInstanceSnapshot&);
};
} // namespace azurerender
