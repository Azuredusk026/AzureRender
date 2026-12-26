#pragma once
#include <array>
#include <cstddef>
#include <optional>
#include <nlohmann/json_fwd.hpp>

namespace azurerender {
struct UnlitTextureLayer {
    enum class Role { Base, Mask, Blend };
    enum class SampleMode { Rgba, RedAsAlpha };
    Role role=Role::Base;
    SampleMode sampleMode=SampleMode::Rgba;
    int texture=-1;
    std::array<float,4> scaleOffset{1,1,0,0},rotation{1,0,0,1};
    std::array<float,2> speed{};
};
struct UnlitTextureLayers {
    enum class Composite { Alpha, Additive };
    enum class FogMode { None, Scene };
    enum class DepthCompare { Less, LessOrEqual };
    enum class Submission { Transparent,OpaqueOverlay,ProjectedHistory,ProjectedReflection };
    Composite composite=Composite::Alpha;
    FogMode fogMode=FogMode::None;
    DepthCompare depthCompare=DepthCompare::Less;
    Submission submission=Submission::Transparent;
    bool attenuateColorBlend=false;
    bool present=false;
    unsigned layerCount=0;
    std::array<UnlitTextureLayer,2> layers{};
    // Analytic source for layer zero. Heights and displacement are in world
    // units. A reflected domain also reflects the returned Z displacement.
    struct NoiseBand {
        std::array<float,2> heights{};
        std::array<float,3> lowerColor{}, upperColor{}, phaseSpeeds{};
        float peak=0.5F, contrast=1, frequency=1, cellDensity=1, displacement=0;
        bool reflectZ=false;
    };
    std::optional<NoiseBand> noiseBand;
    std::array<float,4> tint{1,1,1,1},blendTint{};
    float clockRate=1,clockOffsetSeconds=0;
    float softDistance=1,softBias=0;
    float highlightThreshold=1,highlightGain=0;
    float postExposureWeight=1,globalColorWeight=1;
    bool viewDepthFadePresent=false;
    std::array<float,4> viewDepthFade{};
    bool useVertexColor=false;
    bool softIntersectionEnabled=true,viewCoveragePresent=false;
    std::array<float,4> viewCoverage{0,1,0,1};
    struct WorldRectangle {
        std::array<float,3> origin{}, normal{}, dualU{}, dualV{};
    };
    struct CoverageLayer {
        std::optional<WorldRectangle> worldRectangle;
        bool present=false;
        UnlitTextureLayer sample;
        float threshold=0,gain=1;
    } coverageLayer;
    struct BaseUvDistortion {
        enum class Channels { Red, Rg };
        bool present=false;
        UnlitTextureLayer sample;
        Channels channels=Channels::Red;
        std::array<float,2> scale{},bias{};
    } baseUvDistortion;
};
struct UnlitEffectFrame {
    float exposureGain=1,saturation=1;
    std::array<float,3> colorGain{1,1,1};
};
void validateUnlitEffectFrame(const UnlitEffectFrame&);
// Parsing returns an owned value; resource and feature compatibility is checked
// by the material loader before accepting this surface model.
UnlitTextureLayers parseUnlitTextureLayers(const nlohmann::json&,std::size_t textureCount);
void validateUnlitSubmission(const UnlitTextureLayers&);
double evaluateUnlitMaterialTime(const UnlitTextureLayers&,double presentationSeconds);
std::array<float,2> evaluateUnlitLayerUv(const UnlitTextureLayer&,std::array<float,2>,double materialSeconds);
float evaluateSoftIntersection(float sceneViewZ,float effectViewZ,float distance,float bias);
float evaluateUnlitViewDepthFade(const UnlitTextureLayers&,float effectViewZ);
float evaluateUnlitViewCoverage(const UnlitTextureLayers&,float interpolatedNormalDotView);
float evaluateUnlitCoverageLayer(const UnlitTextureLayers::CoverageLayer&,std::array<float,4> sample);
std::array<float,2> evaluateUnlitBaseUvDistortion(const UnlitTextureLayers::BaseUvDistortion&,std::array<float,4> sample);
// Samples and output are linear, straight RGBA. Node opacity is applied once.
std::array<float,4> evaluateUnlitTextureLayers(const UnlitTextureLayers&,
    std::array<float,4> baseSample,std::array<float,4> secondSample,
    float softIntersection,float nodeOpacity,const UnlitEffectFrame&,
    std::optional<float> effectViewZ=std::nullopt,std::array<float,4> vertexColor={1,1,1,1},
    std::optional<float> interpolatedNormalDotView=std::nullopt,
    std::optional<std::array<float,4>> coverageSample=std::nullopt);
}
