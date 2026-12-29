#pragma once

#include "render/features/FeatureColorPass.hpp"
#include "render/features/granular/ContactSpray.hpp"
#include "render/CameraProjection.hpp"

namespace azurerender::granular {

struct SprayView {
    internal::Matrix4 viewProjection;
    Vec4 right, up, chart, sun;
    std::array<ContactSpray::Event, ContactSpray::capacity> events;
};

struct SprayTint {
    Vec4 light, shade;
};

// Procedural billboards use the same opaque scene depth as the actor. Only
// short-lived source events cross the CPU/GPU boundary, never the particles.
class SprayDraw {
public:
    SprayDraw(const RenderDeviceContext&, const RenderViewContext&, const rhi::GpuBuffer& terrain);
    void draw(RenderGraph&, const RenderFrameContext&, const FeatureSampler&,
              const SprayView&, unsigned count, const SprayTint&, RenderGraph::ResourceId terrain);
private:
    rhi::IGpuAllocator& allocator_;
    FeatureBindings bindings_;
    std::vector<std::unique_ptr<FeatureBuffer>> slots_;
    FeatureColorPass layer_;
};
} // namespace azurerender::granular
