#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include "render/features/FeatureColorPass.hpp"
#include "render/features/ocean/GerstnerSurface.hpp"
#include "scene/WaterMediumComponent.hpp"
#include "render/features/water/VolumeScatter.hpp"
#include "render/features/water/WaterDetail.hpp"

namespace azurerender {

class WaterMediumFeature final : public IExecutableRenderFeature {
public:
    std::string_view name() const noexcept override { return "environment.water-medium"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::Transparent; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == stage() || phase == RenderFeatureStage::OpaqueScene ||
               phase == RenderFeatureStage::ComputePrepass;
    }
    bool supportsMultisampleShading() const noexcept override { return false; }
    void attach(const RenderContext&) override {}
    void prepare(const SceneFrameData&) override;
    void resize(const RenderContext&) override;
    void declarePasses(RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override;
    void declareStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&,
                            const RenderContext&, RenderGraphBlackboard&) override;
    void detach(const RenderContext&) noexcept override;

private:
    using Vec4 = std::array<float, 4>;
    struct Parameters {
        internal::Matrix4 inverseVP;
        ocean::WaveTrain waves;
        Vec4 eye, grid, lengths, absorption, scatter, ambient, layer, region, radii;
        internal::Matrix4 viewProjection;
        Vec4 caustic, particles, lens, viewport;
        water::LightBlock light;
    };
    void ensureResources(const RenderContext&);
    void missingOcean();
    bool active_ = false;
    bool missingReported_ = false;
    bool missingShadow_ = false;
    float seconds_ = 0.F;
    CameraViewDescriptor camera_;
    OceanSurfaceComponent ocean_;
    WaterMediumComponent settings_;
    std::vector<std::unique_ptr<FeatureBuffer>> frames_;
    std::unique_ptr<FeatureSampler> point_, repeat_, linear_;
    std::unique_ptr<FeatureBuffer> noise_;
    std::unique_ptr<FeatureTexture> endpoints_;
    std::unique_ptr<FeatureBindings> pathSets_, resolveSets_;
    std::unique_ptr<FeatureComputeKernel> path_;
    std::unique_ptr<FeatureColorPass> resolve_, snow_;
    std::unique_ptr<water::CausticMap> flux_;
    std::unique_ptr<water::WideGlow> glow_;
    std::unique_ptr<water::VolumeScatter> scatter_;
};

} // namespace azurerender
