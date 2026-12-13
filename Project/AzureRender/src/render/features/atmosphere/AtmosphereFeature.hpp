#pragma once

#include "extensions/IExecutableRenderFeature.hpp"
#include "render/features/EnvironmentLighting.hpp"
#include "scene/EnvironmentComponents.hpp"
#include "render/features/FeatureColorPass.hpp"
#include "render/CameraProjection.hpp"

namespace azurerender {
struct AtmosphereLighting {
    FeatureImageBinding transmittance, multipleScattering, skyView, aerialPerspective;
    std::array<float, 3> sunDirection, solarIrradiance;
    std::array<float,4> fog;
    std::array<float,3> fogTint;
    std::array<float,2> planetRadiusAndHeight;
    bool opticalTablesChanged{};
};
inline bool canReuseAtmosphereLighting(bool previouslyEnabled,const AtmosphereLighting* current) noexcept {
    return previouslyEnabled==(current!=nullptr) && (!current || !current->opticalTablesChanged);
}
inline constexpr RenderGraphKey<AtmosphereLighting> atmosphereLighting{"environment.atmosphere"};

class AtmosphereFeature final : public IExecutableRenderFeature {
public:
    std::string_view name() const noexcept override { return "environment.atmosphere"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::SkyAtmosphere; }
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override { composite_.reset(); }
    bool supportsMultisampleShading() const noexcept override { return false; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == RenderFeatureStage::ComputePrepass || phase == stage() || phase == RenderFeatureStage::OpaqueScene
            || phase == RenderFeatureStage::Transparent;
    }
    void declareStagePasses(RenderFeatureStage, RenderGraph&, const SceneGraphResources&, const RenderContext&, RenderGraphBlackboard&) override;
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override { pending_.reset(); }
    void detach(const RenderContext&) noexcept override;
private:
    using Vector4 = std::array<float,4>;
    using OpticalKey = std::array<Vector4, 6>;
    struct Push { Vector4 sphere, rayleighMie, ozoneMie, sun, solar, ground, profile; };
    AtmosphereComponent settings_{};
    float observerAltitude_ = 1.8F;
    std::array<std::unique_ptr<FeatureTexture>, 4> tables_;
    std::unique_ptr<FeatureBindings> bindings_;
    std::unique_ptr<FeatureComputeKernel> kernel_;
    struct ViewPush { internal::Matrix4 viewProjection; Vector4 observer,sun,solar,shell; };
    CameraViewDescriptor camera_;
    std::unique_ptr<FeatureBindings> drawBindings_;
    std::unique_ptr<FeatureSampler> linear_, nearest_;
    std::unique_ptr<FeatureColorPass> composite_;
    std::optional<OpticalKey> submitted_, pending_;
};
} // namespace azurerender
