#pragma once
#include "scenes/mesh/MeshGraphData.hpp"
#include "scenes/mesh/ShadowResources.hpp"
#include "render/RenderContext.hpp"

namespace azurerender {
namespace mesh {
struct MeshViewData;
struct MeshInventory;
struct MeshMaterialResources;
struct MeshLighting;
struct GeometryResources;
struct SurfaceResources;
}

// Caster draws borrow immutable pose data. The pass owns atlas bindings,
// per-slot history and the lifetime of all shadow-specific GPU allocations.
class ShadowFeature final : public IExecutableRenderFeature {
public:
    ShadowFeature(const RenderDeviceContext& device, const mesh::MeshViewData& view,
                  const mesh::MeshInventory& inventory, mesh::MeshMaterialResources& bindings,
                  mesh::MeshLighting& lighting, const mesh::GeometryResources& geometry,
                  mesh::SurfaceResources& surface, mesh::ShadowResources& shadows)
        : device_(device), view_(view), inventory_(inventory), bindings_(bindings), lighting_(lighting),
          skin_(geometry), surface_(surface), shadows_(shadows) {}
    std::string_view name() const noexcept override { return "shadows"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::Shadow; }
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    struct CameraBasis {
        std::array<float, 3> forward, right, up, worldUp;
        float aspect, halfFovTangent;
    };
    struct CascadeScale {
        std::array<float, 4> depthRanges{}, worldDiameters{};
    };
    CascadeScale fitCascades(const CameraBasis&, const std::array<float, 3>& lightDirection);
    void bindInstances();
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override;
    void detach(const RenderContext&) noexcept override;

private:
    const RenderDeviceContext& device_;
    const mesh::MeshViewData& view_;
    const mesh::MeshInventory& inventory_;
    mesh::MeshMaterialResources& bindings_;
    mesh::MeshLighting& lighting_;
    const mesh::GeometryResources& skin_;
    mesh::SurfaceResources& surface_;
    mesh::ShadowResources& shadows_;
    VkExtent2D extent_{};
    void initializeShadowHistory(const RenderContext&);
    void destroyShadowHistory() noexcept;
    void recordShadowHistoryReady(rhi::ICommandRecorder&, unsigned);
    void recordObjectShadows(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                             rhi::ICommandRecorder& commands);
    void recordShadowDraws(const RenderContext& context, std::uint32_t firstCascade = 0,
                           std::uint32_t cascadeCount = mesh::kShadowCascadeCount,
                           const SceneInstanceSnapshot* snapshot = nullptr,
                           rhi::ICommandRecorder* recordingCommands = nullptr,
                           const ObjectShadowPage* objectPage = nullptr);
};
} // namespace azurerender
