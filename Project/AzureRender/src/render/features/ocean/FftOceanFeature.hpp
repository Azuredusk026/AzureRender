#pragma once
#include "extensions/IExecutableRenderFeature.hpp"
#include "render/features/FeatureColorPass.hpp"
#include "render/CameraProjection.hpp"
#include "scene/EnvironmentComponents.hpp"

namespace azurerender {
struct OceanWaves {
    FeatureImageBinding displacement, normalsFoam;
    float patchLength;
    unsigned cascades;
};
inline constexpr RenderGraphKey<OceanWaves> oceanWaves{"environment.ocean-waves"};

class FftOceanFeature final : public IExecutableRenderFeature {
public:
    explicit FftOceanFeature(unsigned resolution = 128) : size_(resolution) {}
    std::string_view name() const noexcept override { return "environment.fft-ocean"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::ComputePrepass; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == stage() || phase == RenderFeatureStage::WaterSurface;
    }
    bool supportsMultisampleShading() const noexcept override { return false; }
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override { surface_.reset(); }
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void declareStagePasses(RenderFeatureStage,RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void detach(const RenderContext&) noexcept override;
private:
    struct SpectrumPush { unsigned n,cascades; float patch,time; std::array<float,2> wind; float amplitude,pad; };
    struct SurfacePush { internal::Matrix4 viewProjection; std::array<float,4> eye,levels,sun,light; };
    unsigned size_;
    float seconds_{};
    CameraViewDescriptor camera_;
    OceanSurfaceComponent settings_;
    std::vector<std::unique_ptr<FeatureBuffer>> noise_;
    std::vector<std::optional<unsigned>> seeds_;
    std::unique_ptr<FeatureBuffer> frequencies_, rows_;
    std::unique_ptr<FeatureTexture> displacement_, normals_, fallback_;
    std::unique_ptr<FeatureBindings> computeBindings_,drawBindings_;
    std::unique_ptr<FeatureComputeKernel> fft_;
    std::unique_ptr<FeatureColorPass> surface_;
    std::unique_ptr<FeatureSampler> repeat_,clamp_;
};
} // namespace azurerender
