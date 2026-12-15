#pragma once
#include "render/features/EnvironmentLighting.hpp"
#include "render/features/FeatureColorPass.hpp"
#include "render/CameraProjection.hpp"
#include "scene/EnvironmentComponents.hpp"

namespace azurerender {
inline constexpr RenderGraphKey<internal::Matrix4> cloudHistoryProjection{"environment.cloud-history-projection"};
class VolumetricCloudsFeature final : public IExecutableRenderFeature {
public:
    std::string_view name() const noexcept override { return "environment.volumetric-clouds"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::ComputePrepass; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase==stage() || phase==RenderFeatureStage::OpaqueScene || phase==RenderFeatureStage::Volumetric;
    }
    bool supportsMultisampleShading() const noexcept override { return false; }
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void declareStagePasses(RenderFeatureStage,RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override { pendingNoise_=pendingHistory_=false; }
    void detach(const RenderContext&) noexcept override;
private:
    using Vec4=std::array<float,4>;
    struct FrameParameters {
        internal::Matrix4 vp,previousVP,inverseVP;
        Vec4 eyeTime, layer, wind, sun, irradiance, temporal, curvature, scattering, tint, shadow;
        std::array<float,2> atmosphereShell;
    };
    struct ViewPush {internal::Matrix4 vp;Vec4 eye;};
    struct Medium {FeatureImageBinding shape,detail,weather,shadow;};
    inline static constexpr RenderGraphKey<Medium> medium{"environment.cloud-medium"};
    void receiver(RenderGraph&,const SceneGraphResources&,const RenderContext&,const FeatureImageBinding&);
    struct Resolved {FeatureImageBinding current,dist;};
    inline static constexpr RenderGraphKey<Resolved> resolved{"environment.cloud-layer"};
    void composite(RenderGraph&,const SceneGraphResources&,const RenderContext&,const Resolved&);
    Resolved integrate(RenderGraph&,const SceneGraphResources&,const RenderContext&,const Medium&,const AtmosphereLighting*);
    struct ParameterSlot {
        std::unique_ptr<FeatureBuffer> shadow, integration;
    };
    struct History {
        std::unique_ptr<FeatureTexture> color, distance;
    };
    RenderGraph::ResourceId upload(RenderGraph&, const RenderContext&, FeatureBuffer&, const char*) const;
    std::size_t nextHistory() const noexcept { return (last_ + 1) % history_.size(); }
    std::array<std::unique_ptr<FeatureTexture>,2> noise_;
    std::vector<History> history_;
    std::unique_ptr<FeatureTexture> shadow_,weather_,rawColor_,traceColor_,traceDepth_;
    std::vector<ParameterSlot> parameters_;
    std::unique_ptr<FeatureSampler> linear_,repeat_,nearest_;
    std::unique_ptr<FeatureBindings> noiseSets_,shadowSets_,marchSets_,temporalSets_,receiverSets_,compositeSets_;
    std::unique_ptr<FeatureComputeKernel> noiseKernel_,shadowKernel_,marchKernel_,weatherKernel_,temporalKernel_;
    std::unique_ptr<FeatureColorPass> receiverPass_,compositePass_;
    VolumetricCloudComponent settings_;
    EnvironmentSun authoredSun_;
    CameraViewDescriptor camera_;
    FrameParameters frame_{},previous_{};
    float time_{};
    unsigned serial_=0;
    std::size_t last_=0;
    bool hasNoise_=false,hasHistory_=false,pendingNoise_=false,pendingHistory_=false;
};
}
