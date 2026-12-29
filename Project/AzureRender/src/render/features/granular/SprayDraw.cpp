#include "render/features/granular/SprayDraw.hpp"
#include "render/UniversalFrameData.hpp"

#include <cstring>

namespace azurerender::granular {
static_assert(sizeof(SprayView) == 128 + 32 * ContactSpray::capacity);
static_assert(sizeof(SprayTint) == 32);

SprayDraw::SprayDraw(const RenderDeviceContext& context, const RenderViewContext& view,
                     const rhi::GpuBuffer& terrain)
    : allocator_(*context.allocator),
      bindings_(*context.rhi, {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
                               {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
                               {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT}},
                context.maxFramesInFlight, {VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(SprayTint)}),
      layer_(context, view, "granular_spray.vert", "granular_spray.frag", bindings_.layout(), false) {
    for (unsigned slot = 0; slot < context.maxFramesInFlight; ++slot) {
        slots_.push_back(std::make_unique<FeatureBuffer>(allocator_, sizeof(SprayView), true));
        bindings_.buffer(slot, 0, slots_.back()->value());
        bindings_.buffer(slot, 2, terrain);
    }
}

void SprayDraw::draw(RenderGraph& graph, const RenderFrameContext& frame,
                     const FeatureSampler& sampler, const SprayView& view, unsigned count,
                     const SprayTint& tint, RenderGraph::ResourceId terrain) {
    const auto& resources = frame.blackboard.require(universal::resources);
    const auto& camera = frame.blackboard.require(universal::camera);
    const unsigned slot = frame.recording.currentFrame;
    const auto& stream = *slots_.at(slot);
    const auto& buffer = stream.value();
    std::memcpy(buffer.mapped, &view, sizeof(view));
    allocator_.flush(buffer, 0, sizeof(view));
    bindings_.screen(slot, 1, graph, resources.depth, sampler, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    constexpr unsigned verticesPerSource = 32 * 6;
    const auto pass = layer_.schedule(graph, resources, camera.renderExtent, "granular.spray",
                                      bindings_.set(slot), tint, count * verticesPerSource);
    graph.use(pass, stream.import(graph, "granular.spray-events", true), RenderGraphUsage::VertexStorage, false);
    graph.use(pass, terrain, RenderGraphUsage::VertexStorage, false);
    graph.use(pass, resources.depth, RenderGraphUsage::Sampled, false);
}
} // namespace azurerender::granular
