#pragma once

#include "render/features/FeatureColorPass.hpp"
#include "render/features/granular/ContactSpray.hpp"
#include "render/CameraProjection.hpp"

namespace azurerender::granular {

struct SprayView {
    internal::Matrix4 viewProjection;
    Vec4 right, up, chart, sun, eyeTime, wind;
    std::array<std::uint32_t, 4> domain{};
    std::array<ContactSpray::Event, ContactSpray::capacity> events;
};

struct SprayTint {
    Vec4 light, shade;
};

// Airborne grains and wind-driven veils share a depth sampler, height grid
// and frame slot. Disabled layers do not need a pipeline or a graph pass.
class SprayDraw {
public:
    SprayDraw(const RenderDeviceContext&, const rhi::GpuBuffer& terrain);
    void draw(RenderGraph&, const RenderDeviceContext&, const RenderViewContext&,
              const RenderFrameContext&, const FeatureSampler&, const SprayView&, unsigned count,
              const SprayTint&, RenderGraph::ResourceId terrain);
private:
    rhi::IGpuAllocator& allocator_;
    FeatureBindings bindings_;
    std::vector<std::unique_ptr<FeatureBuffer>> slots_;
    std::unique_ptr<FeatureColorPass> particles_, drift_;
};
} // namespace azurerender::granular
