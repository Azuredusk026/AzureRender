#pragma once
#include "scenes/mesh/MeshGraphData.hpp"
#include "scenes/mesh/ReflectionResources.hpp"
#include "render/RenderContext.hpp"

namespace azurerender {
namespace mesh {
struct MeshViewData;
struct MeshInventory;
struct MeshMaterialResources;
struct GeometryResources;
struct SurfaceResources;
}
class SkinningAndCullingFeature;
class MeshDrawEncoder;
class ReflectionFeature final : public IExecutableRenderFeature {
public:
    ReflectionFeature(const RenderDeviceContext& device, mesh::MeshViewData& view,
                      const mesh::MeshInventory& inventory, mesh::MeshMaterialResources& bindings,
                      mesh::GeometryResources& skin, mesh::SurfaceResources& surface,
                      mesh::ReflectionResources& reflection, SkinningAndCullingFeature& skinning,
                      MeshDrawEncoder& draws)
        : device_(device), view_(view), inventory_(inventory), bindings_(bindings), skin_(skin), surface_(surface),
          reflection_(reflection), skinningFeature_(skinning), draws_(draws) {}
    std::string_view name() const noexcept override { return "reflections"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == RenderFeatureStage::Shadow || phase == RenderFeatureStage::OpaqueScene;
    }
    RenderPassEvent passEvent(RenderFeatureStage phase) const noexcept override {
        return phase == RenderFeatureStage::Shadow ? RenderPassEvent::AfterShadows : RenderPassEvent::BeforeGbuffer;
    }
    void declareStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&, const RenderContext&,
                            RenderGraphBlackboard&) override;
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    void bindDescriptors();
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override;
    void detach(const RenderContext&) noexcept override;
    bool screenReflectionTemporalPrepared() const noexcept {
        return reflection_.reprojection || reflection_.projectedReflectionHistoryPrepared;
    }
    bool screenReflectionPrepared() const noexcept {
        return reflection_.screenReflections || reflection_.projectedReflections;
    }
    ReflectionFilterOutput screenReflectionOutput(unsigned slot) const;
    const char* screenReflectionProducer(unsigned slot) const;
    std::string screenReflectionFallback(unsigned slot) const;

private:
    decltype(RenderViewContext::resolveFeatureCameras) resolveCameras_{};
    std::optional<FeatureCameraTarget> target_;
    FeatureCameraTarget resolveMirror(const SceneFrameData&, const std::string&, const PlanarReflectionView&) const;
    std::optional<CharacterResource> declarePlanar(RenderGraph&, const RenderContext&,
                                                   const CharacterGeometryBindings&,
                                                   std::optional<CharacterResource> grid);
    const RenderDeviceContext& device_;
    mesh::MeshViewData& view_;
    const mesh::MeshInventory& inventory_;
    mesh::MeshMaterialResources& bindings_;
    mesh::GeometryResources& skin_;
    mesh::SurfaceResources& surface_;
    mesh::ReflectionResources& reflection_;
    SkinningAndCullingFeature& skinningFeature_;
    MeshDrawEncoder& draws_;
    std::shared_ptr<const PlanarReflectionGpu::Draws> freezeReflectionDraws(std::size_t slot) const;
    void createScreenReflectionResources(const RenderContext&);
    void destroyScreenReflectionResources();
    void destroyReflectionHistoryResources();
    void createReflectionMotionResources(const RenderContext&);
    void createProjectedHistoryLayer(const RenderContext&);
    void destroyProjectedHistoryLayer() noexcept;
    rhi::RenderPassBeginDesc projectedHistoryLayerBegin(const RenderContext&) const;
    bool reflectionHistoryAvailable(unsigned slot) const noexcept;
    void recordScreenReflection(rhi::ICommandRecorder&, unsigned, const ReflectionTraceInputs&,
                                const ReflectionTraceView&, const ScreenSpaceReflectionSettings&);
    VkFramebuffer reflectionMotionFramebuffer(unsigned slot) const;
    void publishScreenReflectionOutput(unsigned frame);
};
} // namespace azurerender
