#include "render/features/granular/SurfaceField.hpp"

namespace azurerender::granular {
SurfaceField::SurfaceField(rhi::IRhi& gpu, const std::string& shaderDirectory)
    : bindings_(gpu, {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT},
                      {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT}},
                2, {VK_SHADER_STAGE_COMPUTE_BIT, sizeof(EvolutionPush)}),
      kernel_(gpu, shaderDirectory + "/granular_evolve.comp.spv", bindings_.layout(), 1) {
    for (auto& buffer : buffers_)
        buffer = std::make_unique<FeatureBuffer>(gpu.allocator(), bytes, false,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    for (unsigned i = 0; i != 2; ++i) {
        bindings_.buffer(i, 0, at(i));
        bindings_.buffer(i, 1, at(1 - i));
    }
}

RenderGraph::ResourceId SurfaceField::schedule(RenderGraph& graph, const Evolution& step) {
    const auto target = step.next.buffer;
    if (!step.passes) return buffers_.at(target)->import(graph, "granular.retained");
    const RenderGraph::ResourceId cells[] = {buffers_[0]->import(graph, "granular.field-a"),
                                              buffers_[1]->import(graph, "granular.field-b")};
    unsigned source = target ^ (step.passes & 1U);
    for (unsigned i = 0; i < step.passes; ++i) {
        const auto push = step.substep(i);
        const auto pass = graph.addCommandPass("granular.evolve-" + std::to_string(i),
            [this, source, push](auto& cmd) {
                constexpr auto groups = (resolution + 7) / 8;
                kernel_.dispatch(cmd, 0, bindings_.set(source), push, groups, groups);
            });
        graph.use(pass, cells[source], RenderGraphUsage::Storage, false);
        source ^= 1;
        graph.use(pass, cells[source], RenderGraphUsage::Storage, true);
    }
    return cells[target];
}
} // namespace azurerender::granular
