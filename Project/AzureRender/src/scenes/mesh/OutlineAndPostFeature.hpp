#pragma once
#include "scenes/mesh/MeshGraphData.hpp"
#include "scenes/mesh/OutlineResources.hpp"
#include "render/OutlineMaskLayout.hpp"
#include "render/RenderContext.hpp"

namespace azurerender {
namespace mesh {
struct MeshViewData;
struct MeshInventory;
struct MeshMaterialResources;
struct SurfaceResources;
struct GeometryResources;
}

class OutlineAndPostFeature final : public IExecutableRenderFeature {
public:
    OutlineAndPostFeature(const RenderDeviceContext& device, const mesh::MeshViewData& view,
                          mesh::MeshInventory& inventory, mesh::MeshMaterialResources& bindings,
                          mesh::GeometryResources& skin, const mesh::SurfaceResources& surface,
                          mesh::OutlineResources& outline)
        : device_(device), view_(view), inventory_(inventory), bindings_(bindings), skin_(skin), surface_(surface),
          outline_(outline) {}
    std::string_view name() const noexcept override { return "outline-post"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::OpaqueScene; }
    RenderPassEvent passEvent(RenderFeatureStage) const noexcept override { return RenderPassEvent::BeforeGbuffer; }
    bool configureProjection();
    void uploadProjection(VkDeviceSize limit);
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    void prepare(const SceneFrameData&) override;
    void publishMask(RecordingBufferSet&);
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                       RenderGraphBlackboard&) override;
    void detach(const RenderContext&) noexcept override;
    bool usesLocalPass() const noexcept { return outline_.localPass != nullptr; }
    VkRenderPass createLocalPass(const RenderContext&);
    void releaseLocalPass() noexcept { outline_.localPass.reset(); }
    void releaseLocalTargets() noexcept {
        if (outline_.localPass) outline_.localPass->releaseTargets();
    }
    void retireLocalRead(unsigned slot, rhi::LocalReadReport& report) {
        if (outline_.localPass) outline_.localPass->retire(slot, report);
    }
    enum class OutlineShellPass { Color, SnapshotDepth, ReferenceDepth };
    void recordOutlineShells(const mesh::MeshRecording& context, const SceneInstanceSnapshot& snapshot,
                             rhi::ICommandRecorder& commands, const std::vector<scene::InstanceSpan>& spans,
                             OutlineShellPass pass, SceneSubmissionCounters* counters = nullptr,
                             std::optional<std::size_t> spanIndex = std::nullopt);

    RenderGraph::PassId declareLocalLighting(RenderGraph&, const SceneGraphResources&, const RenderContext&,
                                             const std::vector<VkClearValue>&, rhi::VulkanLocalReadPass::Draw,
                                             rhi::VulkanLocalReadPass::Draw);

private:
    const RenderDeviceContext& device_;
    const mesh::MeshViewData& view_;
    mesh::MeshInventory& inventory_;
    mesh::MeshMaterialResources& bindings_;
    mesh::GeometryResources& skin_;
    const mesh::SurfaceResources& surface_;
    mesh::OutlineResources& outline_;
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    OutlineMaskLayout currentMask_;
    void releaseMasks() noexcept;
    void recordOutlineMask(const mesh::MeshRecording& context, const SceneInstanceSnapshot& snapshot,
                           rhi::ICommandRecorder& commands);
};
} // namespace azurerender
