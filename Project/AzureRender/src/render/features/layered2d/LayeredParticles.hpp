#pragma once

#include "assets/Layered2DState.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include <optional>

namespace azurerender {
struct RenderContext;

// The owner creates this only for scenes containing emitters, and retires it
// before the compatible plate render pass. A separate slot serves each origin.
class LayeredParticles final {
public:
    struct Batch {
        float depth;
        unsigned first, count;
    };
    struct Frame {
        std::optional<RenderGraph::ResourceId> vertices;
        std::vector<Batch> batches;
    };

    LayeredParticles(const RenderContext& context, VkRenderPass pass, unsigned slots,
                     const Layered2DScene& scene);
    ~LayeredParticles();
    LayeredParticles(const LayeredParticles&) = delete;
    Frame simulate(RenderGraph& graph, unsigned index, const Layered2DScene& scene,
                   const Layered2DState& state, float seconds, bool outgoing);
    void record(rhi::ICommandRecorder& commands, unsigned index, const Batch& batch,
                float clipX, float clipY) const;

private:
    struct Slot {
        std::unique_ptr<FeatureBuffer> emitters, particles;
    };
    rhi::IRhi& backend_;
    std::vector<Slot> frames_;
    FeatureBindings simulation_, geometry_;
    FeatureComputeKernel advance_;
    VkPipeline pipeline_{};
};
} // namespace azurerender
