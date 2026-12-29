#pragma once

#include "render/features/FeatureColorPass.hpp"
#include "render/features/granular/HeightGrid.hpp"
#include "render/features/granular/SprayDraw.hpp"
#include "render/features/granular/SurfaceMesh.hpp"

namespace azurerender::granular {
struct SurfaceView {
    scene::GranularSurface settings;
    SurfaceInput input;
    std::uint64_t generation = 0;
};

struct SurfaceBatch {
    const History& state;
    const Refinement& active;
    const ContactSpray& spray;
    RenderGraph::ResourceId field;
    const rhi::GpuBuffer& displacement;
};

class SurfaceDraw {
public:
    SurfaceDraw(const RenderDeviceContext& context, const HeightGrid& height);
    void resize() { layer_.reset(); spray_.reset(); }
    void draw(RenderGraph&, const RenderDeviceContext&, const RenderViewContext&,
              const RenderFrameContext&, const SurfaceView&, const SurfaceBatch&);
private:
    struct Slot {
        std::unique_ptr<FeatureBuffer> parameters, indices;
        std::optional<Refinement> previous;
        std::uint32_t indexCount = 0;
        void updateIndices(rhi::IGpuAllocator&, const Refinement&);
    };
    Vec4 chart_{};
    std::vector<Slot> slots_;
    std::unique_ptr<FeatureBuffer> heights_;
    FeatureSampler point_;
    FeatureBindings bindings_;
    std::unique_ptr<FeatureColorPass> layer_;
    std::unique_ptr<SprayDraw> spray_;
};
} // namespace azurerender::granular
