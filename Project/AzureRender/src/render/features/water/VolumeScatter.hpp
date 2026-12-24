#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include "render/CameraProjection.hpp"
#include "render/features/FeatureGpuResources.hpp"
#include "scene/WaterMediumComponent.hpp"

#include <optional>

namespace azurerender::water {

class VolumeScatter final {
public:
    void resize() noexcept;
    std::optional<FeatureImageBinding> schedule(RenderGraph&, const RenderContext&, const RenderGraphBlackboard&,
        const CameraViewDescriptor&, const WaterMediumComponent&, const FeatureBuffer& parameters,
        RenderGraph::ResourceId, const FeatureImageBinding& endpoints);
private:
    void initialize(const RenderContext&);
    bool missingShadow_{};
    std::unique_ptr<FeatureSampler> point_, linear_;
    std::unique_ptr<FeatureTexture> half_, full_;
    std::unique_ptr<FeatureBuffer> noise_;
    std::vector<std::unique_ptr<FeatureBuffer>> frames_;
    std::unique_ptr<FeatureBindings> bindings_;
    std::unique_ptr<FeatureComputeKernel> kernel_;
};
} // namespace azurerender::water
