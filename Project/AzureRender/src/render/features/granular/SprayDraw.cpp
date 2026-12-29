#include "render/features/granular/SprayDraw.hpp"
#include "render/UniversalFrameData.hpp"

#include <cstring>

namespace azurerender::granular {
static_assert(sizeof(SprayView) == 176 + 32 * ContactSpray::capacity);
static_assert(sizeof(SprayTint) == 32);

SprayDraw::SprayDraw(const RenderDeviceContext& context, const rhi::GpuBuffer& terrain)
    : allocator_(*context.allocator),
      bindings_(*context.rhi, {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT},
                               {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
                               {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT}},
                context.maxFramesInFlight, {VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(SprayTint)}) {
    for (unsigned slot = 0; slot < context.maxFramesInFlight; ++slot) {
        slots_.push_back(std::make_unique<FeatureBuffer>(allocator_, sizeof(SprayView), true));
        bindings_.buffer(slot, 0, slots_.back()->value());
        bindings_.buffer(slot, 2, terrain);
    }
}

void SprayDraw::draw(RenderGraph& graph, const RenderDeviceContext& device, const RenderViewContext& context,
                     const RenderFrameContext& frame, const FeatureSampler& sampler, const SprayView& view,
                     unsigned count, const SprayTint& tint, RenderGraph::ResourceId terrain) {
    const bool airborne = view.wind[3] > 0 && view.wind[2] > 0;
    if (airborne && !drift_)
        drift_ = std::make_unique<FeatureColorPass>(device, context, "granular_drift.vert",
                                                     "granular_drift.frag", bindings_.layout(), false);
    if (tint.light[3] > 0 && !particles_)
        particles_ = std::make_unique<FeatureColorPass>(device, context, "granular_spray.vert",
                                                         "granular_spray.frag", bindings_.layout(), false);
    if (!airborne && !count) return;
    const auto& resources = frame.blackboard.require(universal::resources);
    const auto& camera = frame.blackboard.require(universal::camera);
    const unsigned slot = frame.recording.currentFrame;
    const auto& stream = *slots_.at(slot);
    const auto& buffer = stream.value();
    std::memcpy(buffer.mapped, &view, sizeof(view));
    allocator_.flush(buffer, 0, sizeof(view));
    bindings_.screen(slot, 1, graph, resources.depth, sampler, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    const auto data = stream.import(graph, "granular.airborne", true);
    const auto layer = [&](FeatureColorPass& pipeline, const char* name, unsigned vertices, SprayTint color) {
        const auto pass = pipeline.schedule(graph, resources, camera.renderExtent, name, bindings_.set(slot),
                                            color, vertices);
        graph.use(pass, data, RenderGraphUsage::VertexStorage, false);
        graph.use(pass, terrain, RenderGraphUsage::VertexStorage, false);
        graph.use(pass, resources.depth, RenderGraphUsage::Sampled, false);
    };
    if (airborne) {
        const auto tiles = view.domain[0], segments = view.domain[1];
        auto dust = tint;
        dust.light[3] = view.wind[3];
        layer(*drift_, "granular.drift", tiles * tiles * segments * 2 * 6, dust);
    }
    if (count && tint.light[3] > 0)
        layer(*particles_, "granular.spray", count * 32 * 6, tint);
}
} // namespace azurerender::granular
