#pragma once
#include "scenes/mesh/MeshGraphData.hpp"
#include "render/RenderContext.hpp"

namespace azurerender {
namespace mesh {
struct MeshInventory;
struct MeshMaterialResources;
struct MeshViewData;
struct SurfaceResources;
struct GeometryResources;
}
class MeshDrawEncoder;

class DepthOnlyFeature final : public IExecutableRenderFeature {
public:
    DepthOnlyFeature(const RenderDeviceContext& device, mesh::MeshViewData& view,
                     const mesh::MeshInventory& inventory, mesh::MeshMaterialResources& bindings,
                     const mesh::SurfaceResources& surface, const mesh::GeometryResources& geometry,
                     MeshDrawEncoder& draws)
        : device_(device), view_(view), inventory_(inventory), bindings_(bindings), surface_(surface),
          geometry_(geometry), draws_(draws) {}
    std::string_view name() const noexcept override { return "depth-only"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard&) override;
    void detach(const RenderContext&) noexcept override;

private:
    const RenderDeviceContext& device_;
    mesh::MeshViewData& view_;
    const mesh::MeshInventory& inventory_;
    mesh::MeshMaterialResources& bindings_;
    const mesh::SurfaceResources& surface_;
    const mesh::GeometryResources& geometry_;
    MeshDrawEncoder& draws_;
    std::shared_ptr<const SceneInstanceSnapshot> frame_;
};
} // namespace azurerender
