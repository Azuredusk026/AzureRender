#pragma once

#include "render/features/FeatureGpuResources.hpp"
#include "extensions/IExecutableRenderFeature.hpp"

namespace azurerender {
struct OceanWaves;

namespace water {
class CausticMap final {
public:
    FeatureImageBinding schedule(RenderGraph&, const RenderContext&, const OceanWaves&,
                                 const FeatureBuffer& parameters, RenderGraph::ResourceId);
private:
    void initialize(const RenderContext&);
    std::unique_ptr<FeatureTexture> map_;
    std::unique_ptr<FeatureBuffer> deposits_;
    std::unique_ptr<FeatureSampler> repeat_;
    std::unique_ptr<FeatureBindings> sets_;
    std::unique_ptr<FeatureComputeKernel> kernel_;
};

class WideGlow final {
public:
    FeatureImageBinding schedule(RenderGraph&, const RenderContext&, const FeatureBuffer&,
                                 RenderGraph::ResourceId, const FeatureImageBinding& endpoints,
                                 const FeatureImageBinding* scattering, unsigned scale);
private:
    std::unique_ptr<FeatureTexture> glow_;
    std::unique_ptr<FeatureSampler> point_;
    std::unique_ptr<FeatureBindings> sets_;
    std::unique_ptr<FeatureComputeKernel> kernel_;
};
} // namespace water
} // namespace azurerender
