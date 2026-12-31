#pragma once

#include "scenes/mesh/MeshSurfaceGraph.hpp"
#include "scenes/mesh/SurfaceResources.hpp"

namespace azurerender {
namespace mesh {
struct MeshMaterialResources;
struct MeshViewData;
struct MeshInventory;
struct MeshLighting;
struct GeometryResources;
struct ShadowResources;
struct ReflectionResources;
struct OutlineResources;
}
class SkinningAndCullingFeature;
class OutlineAndPostFeature;
class MeshDrawEncoder;

class OpaqueAndTransparentFeature final : public IExecutableRenderFeature {
public:
    OpaqueAndTransparentFeature(const RenderDeviceContext& device, mesh::MeshViewData& view,
                                const mesh::MeshInventory& inventory, const mesh::MeshMaterialResources& bindings,
                                const mesh::MeshLighting& lighting, const mesh::GeometryResources& skin,
                                mesh::SurfaceResources& surface, const mesh::ShadowResources& shadows,
                                const mesh::ReflectionResources& reflection, const mesh::OutlineResources& outline,
                                SkinningAndCullingFeature& skinning, OutlineAndPostFeature& post,
                                MeshDrawEncoder& draws)
        : device_(device), view_(view), inventory_(inventory), bindings_(bindings), lighting_(lighting),
          skin_(skin), surface_(surface), shadows_(shadows), reflection_(reflection), outline_(outline),
          skinningFeature_(skinning), outlineFeature_(post), draws_(draws) {}
    std::string_view name() const noexcept override { return "opaque-transparent"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == RenderFeatureStage::ComputePrepass || phase == RenderFeatureStage::SkyAtmosphere ||
               phase == RenderFeatureStage::OpaqueScene;
    }
    RenderPassEvent passEvent(RenderFeatureStage phase) const noexcept override {
        if (phase == RenderFeatureStage::ComputePrepass) return RenderPassEvent::AfterComputePrepass;
        if (phase == RenderFeatureStage::SkyAtmosphere) return RenderPassEvent::AfterSky;
        return RenderPassEvent::Gbuffer;
    }
    void attach(const RenderContext&) override;
    // The reflection target consumes the surface snapshot. Its resolve
    // descriptors can be written only once both attachments are available.
    void bindReflections(const RenderContext&);
    void resize(const RenderContext&) override;
    bool canReusePass(const RenderContext&) const;
    bool compatiblePass() const noexcept { return compatiblePass_; }
    VkFormat snapshotSurfaceFormat(const RenderContext&) const;
    void prepareMaterialParameters();
    void prepare(const SceneFrameData&) override;
    void declareStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&, const RenderContext&,
                            RenderGraphBlackboard&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override;
    void detach(const RenderContext&) noexcept override;

private:
    const RenderDeviceContext& device_;
    mesh::MeshViewData& view_;
    const mesh::MeshInventory& inventory_;
    const mesh::MeshMaterialResources& bindings_;
    const mesh::MeshLighting& lighting_;
    const mesh::GeometryResources& skin_;
    mesh::SurfaceResources& surface_;
    const mesh::ShadowResources& shadows_;
    const mesh::ReflectionResources& reflection_;
    const mesh::OutlineResources& outline_;
    SkinningAndCullingFeature& skinningFeature_;
    OutlineAndPostFeature& outlineFeature_;
    MeshDrawEncoder& draws_;
    bool compatiblePass_ = true;
    void resetSorting() noexcept;
    void createOpaqueSsrResolveDescriptors();
    void writeOpaqueSsrResolveDescriptors();
    void destroyOpaqueSsrResolveDescriptors() noexcept;
    void createSnapshotAttachments(const RenderContext&, SceneMultisampling::SourcePassLease previous = {});
    void releaseSnapshotAttachments();
    bool prepareStaticDraws(const RenderContext&, std::uint64_t previous);

    bool prepareGpuTransparentIndices(std::size_t, const internal::Vector3&);

    void prepareTransparentIndices();

    void declareSurfaceInputs(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                              RenderGraphBlackboard&);
    void declareSnapshot(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&);
    struct MainCounters;
    std::optional<ReferenceVisibility> declareReferenceDepth(RenderGraph&, const CharacterGeometryBindings&,
                                                             std::optional<CharacterResource> objectAtlas);
    MeshDepthCommands declareDepthCommands(RenderGraph&, const SceneGraphResources&,
                                           const CharacterGeometryBindings&, CharacterResource radiance,
                                           const std::shared_ptr<MainCounters>&);
    RenderGraph::PassId declareMaterialDraws(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                                             const CharacterGeometryBindings&, const std::shared_ptr<MainCounters>&,
                                             std::optional<rhi::BufferBarrierDesc> historyReadback);
};
} // namespace azurerender
