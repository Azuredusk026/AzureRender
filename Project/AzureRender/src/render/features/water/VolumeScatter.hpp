#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include "render/features/water/Lighting.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "scene/WaterMediumComponent.hpp"

#include <optional>

namespace azurerender::water {

class VolumeScatter final {
public:
    void resize() noexcept;
    std::optional<FeatureImageBinding> schedule(RenderGraph&, const RenderContext&, const Lighting&,
        const FeatureImageBinding* flux, const WaterMediumComponent&, const FeatureBuffer& parameters,
        RenderGraph::ResourceId, const FeatureImageBinding& endpoints, const FeatureBuffer& noise,
        RenderGraph::ResourceId ranks);
private:
    void initialize(const RenderContext&);
    std::unique_ptr<FeatureSampler> point_, linear_;
    std::unique_ptr<FeatureTexture> half_, full_;
    std::unique_ptr<FeatureBindings> bindings_;
    std::unique_ptr<FeatureComputeKernel> kernel_;
};
} // namespace azurerender::water
