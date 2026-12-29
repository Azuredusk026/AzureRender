#pragma once

#include "render/features/FeatureGpuResources.hpp"
#include "render/features/granular/SurfaceEvolution.hpp"

namespace azurerender::granular {

// The two descriptors are immutable. The graph serializes compute, vertex
// and fragment accesses, including the previous submission's last read.
class SurfaceField {
public:
    static constexpr VkDeviceSize bytes = resolution * resolution * sizeof(std::uint32_t);
    SurfaceField(rhi::IRhi&, const std::string& shaderDirectory);
    RenderGraph::ResourceId schedule(RenderGraph&, const Evolution&);
    const rhi::GpuBuffer& at(unsigned index) const { return buffers_.at(index)->value(); }
private:
    std::array<std::unique_ptr<FeatureBuffer>, 2> buffers_;
    FeatureBindings bindings_;
    FeatureComputeKernel kernel_;
};

} // namespace azurerender::granular
