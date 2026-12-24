#pragma once
#include "extensions/IExecutableRenderFeature.hpp"
#include "render/features/FeatureColorPass.hpp"
#include "render/CameraProjection.hpp"
#include "render/features/ocean/GerstnerSurface.hpp"
#include "scene/EnvironmentComponents.hpp"
#include "render/SampledTextureCache.hpp"

namespace azurerender {
namespace ocean { class ShoreTransport; }
struct OceanWaves {
    FeatureImageBinding displacement, normalsFoam;
    std::array<float,4> lengths;
    unsigned cascades;
};
inline constexpr RenderGraphKey<OceanWaves> oceanWaves{"environment.ocean-waves"};

class FftOceanFeature final : public IExecutableRenderFeature {
public:
    explicit FftOceanFeature(unsigned resolution = 256);
    ~FftOceanFeature() override;
    std::string_view name() const noexcept override { return "environment.fft-ocean"; }
    RenderFeatureStage stage() const noexcept override { return RenderFeatureStage::ComputePrepass; }
    bool participatesIn(RenderFeatureStage phase) const noexcept override {
        return phase == stage() || phase == RenderFeatureStage::WaterSurface;
    }
    bool supportsMultisampleShading() const noexcept override { return false; }
    void attach(const RenderContext&) override;
    void resize(const RenderContext&) override;
    void prepare(const SceneFrameData&) override;
    void declarePasses(RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void declareStagePasses(RenderFeatureStage,RenderGraph&,const SceneGraphResources&,const RenderContext&,RenderGraphBlackboard&) override;
    void onFrameSubmitted(std::uint64_t) noexcept override;
    void onFrameAbandoned() noexcept override;
    void detach(const RenderContext&) noexcept override;
private:
    void configureFoam(const RenderContext& context);
    void prepareFoam();
    struct SpectrumPush { unsigned n,cascades; float patch,time; std::array<float,4> wind,sea,hybrid,lengths,transport; };
    struct SurfacePush { internal::Matrix4 viewProjection; std::array<float,4> eye,levels,sun,light; };
    FeatureImageBinding classifyLens(RenderGraph&,const RenderContext&,const OceanWaves&,
                                     const SurfacePush&,RenderGraph::ResourceId);
    struct SurfaceParameters {
        internal::Matrix4 inverseVP;
        ocean::WaveTrain waves;
        std::array<float,4> optics,tint,scattering,subsurface,fog,cloud,lengths,wind,cloudProjection,foam;
        internal::Matrix4 cloudVP;
        std::array<float,2> planetRadiusAndHeight;
        std::array<float,2> std430Padding;
        std::array<float,4> shore,bed,firstBend,secondBend,shoreGrid;
        std::array<float,4> extinctionAndIor{},indirectAndRange{},layer{},region{},radii{};
    };
    std::vector<std::unique_ptr<FeatureBuffer>> surfaceParameters_;
    std::unique_ptr<FeatureBuffer> gridIndices_;
    unsigned size_;
    float seconds_{};
    CameraViewDescriptor camera_;
    OceanSurfaceComponent settings_;
    std::array<float,4> shore_{},bed_{},firstBend_{},secondBend_{};
    std::vector<std::string> obstacleNodes_;
    std::unique_ptr<ocean::ShoreTransport> transport_;
    std::vector<std::unique_ptr<FeatureBuffer>> noise_;
    std::vector<std::optional<unsigned>> seeds_;
    using SpectrumKey=std::array<float,11>;
    std::optional<SpectrumKey> submittedKey_,pendingKey_;
    unsigned previousFoam_=0,previousSeed_=0;
    float previousTime_=0;
    std::unique_ptr<FeatureBuffer> coefficients_,roots_;
    std::unique_ptr<FeatureTexture> frequencies_,rows_,otherNormals_;
    std::unique_ptr<FeatureTexture> displacement_, normals_, fallback_,fallbackVolume_;
    std::unique_ptr<FeatureBindings> computeBindings_,drawBindings_,depthBindings_;
    std::unique_ptr<FeatureTexture> depthSnapshot_;
    std::unique_ptr<SampledTextureCache> foamTextures_;
    SampledTextureBinding foamDetail_{};
    std::unique_ptr<FeatureBindings> mipBindings_;
    std::unique_ptr<FeatureComputeKernel> mipKernel_,depthKernel_;
    std::unique_ptr<FeatureSampler> nearest_;
    std::unique_ptr<FeatureComputeKernel> fft_;
    std::unique_ptr<FeatureTexture> crossing_;
    std::unique_ptr<FeatureTexture> lensSide_;
    std::unique_ptr<FeatureBindings> lensBindings_;
    std::unique_ptr<FeatureComputeKernel> lensKernel_;
    std::unique_ptr<FeatureColorPass> surface_, interfacePass_;
    std::unique_ptr<FeatureSampler> repeat_,clamp_;
};
} // namespace azurerender
