#pragma once

#include "assets/TextureImportSettings.hpp"
#include "assets/UnlitTextureLayers.hpp"
#include "assets/MorphTargetData.hpp"
#include "assets/MaterialRadiance.hpp"
#include "assets/MaterialDisplayTransform.hpp"
#include "assets/MaterialLighting.hpp"
#include "assets/MaterialCoverage.hpp"
#include "animation/AnimationCurve.hpp"
#include "animation/AnimationClipSample.hpp"
#include "assets/image/ImageCodec.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {class ImmutableBytes; struct StylizedToon; struct EnvironmentUnlit;}

struct AssetVertex {
    std::array<float, 3> position{};
    std::array<float, 3> normal{0.0F, 1.0F, 0.0F};
    std::array<float, 4> tangent{1.0F, 0.0F, 0.0F, 1.0F};
    std::array<float, 2> texcoord{};
    std::array<std::uint32_t, 4> joints{};
    std::array<float, 4> weights{1.0F, 0.0F, 0.0F, 0.0F};
    std::array<float, 3> morph0{};
    std::array<float, 3> morph1{};
    float browMask = 0.0F;
};

enum class AssetAlphaMode : std::uint32_t {
    Opaque = 0,
    Mask = 1,
    Blend = 2,
};

enum class AssetMaterialClass : std::uint32_t {
    Generic = 0,
    Skin = 1,
    Face = 2,
    Hair = 3,
    Fabric = 4,
    Metal = 5,
    Eye = 6,
    Overlay = 7,
    Emissive = 8,
    Showcase = 9,
    Environment = 10,
};

inline constexpr auto kAssetMaterialClassCount = static_cast<unsigned>(AssetMaterialClass::Environment) + 1;

enum AssetMaterialFeature : std::uint32_t {
    MaterialFeatureStylizedShadow = 1U << 0U,
    MaterialFeatureHairAnisotropy = 1U << 1U,
    MaterialFeatureFaceSdfEligible = 1U << 2U,
    MaterialFeatureEmissiveMask = 1U << 3U,
    MaterialFeatureOverlay = 1U << 4U,
    MaterialFeatureNeutralFallback = 1U << 5U,
    MaterialFeatureBrowOverlay = 1U << 6U,
    MaterialFeatureSurfaceAo = 1U << 7U,
    MaterialFeatureSceneTint = 1U << 8U,
    MaterialFeatureHairRamp = 1U << 9U,
    MaterialFeatureSceneRefraction = 1U << 10U,
    MaterialFeatureDualFaceSdf = 1U << 11U,
    MaterialFeatureShadowColorLut = 1U << 12U,
    MaterialFeatureDiffuseRamp = 1U << 13U,
    MaterialFeatureSilhouetteOutline = 1U << 14U,
    MaterialFeatureMultiplyComposite = 1U << 15U,
    MaterialFeatureHairProjectedRamp = 1U << 16U,
    MaterialFeatureEyeRadialSurface = 1U << 17U,
    MaterialFeatureUnlitSurface = 1U << 18U,
    MaterialFeatureNprDiffuse = 1U << 19U,
    MaterialFeatureExplicitHairFrame = 1U << 20U,
    MaterialFeatureGeometryShadow = 1U << 21U,
    MaterialFeatureSqrtAlphaShadow = 1U << 22U,
    MaterialFeatureHairPixelIntegral = 1U << 23U,
    MaterialFeatureUnlitTextureLayers = 1U << 24U,
    MaterialFeatureIndependentCoverage = 1U << 25U,
    MaterialFeatureR11G11B10Output = 1U << 26U,
    MaterialFeatureMirroredCoarseUv = 1U << 27U,
    MaterialFeatureEllipseMajorCoverage = 1U << 28U,
    MaterialFeatureHairReferenceRasterGrid = 1U << 29U,
    MaterialFeatureShadowCoverageMask = MaterialFeatureGeometryShadow|MaterialFeatureSqrtAlphaShadow,
};

enum class AssetFaceSdfChannel : std::uint32_t {
    Red = 0,
    Green = 1,
    Blue = 2,
    Alpha = 3,
};

struct AssetFaceSdfProfile {
    static constexpr std::uint32_t kSchemaVersion = 1;

    bool present = false;
    bool authoredMaskMip = false;
    std::uint32_t schemaVersion = kSchemaVersion;
    struct Highlight {
        bool present=false;
        std::array<float,2> viewOffset{};
    } highlight;
    std::array<float,9> headBasis{1,0,0,0,1,0,0,0,1};
    std::vector<std::uint8_t> pixels;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    AssetFaceSdfChannel channel = AssetFaceSdfChannel::Red;
    AssetFaceSdfChannel maskChannel = AssetFaceSdfChannel::Alpha;
    bool shadowOnLowValues = true;
    bool mirrorHorizontal = false;
    std::uint32_t headNode = 0;
    std::string headNodeName;
};

struct AssetMaterialFrame {
    bool present=false;
    std::uint32_t node=0;
    std::string nodeName;
    std::array<float,9> basis{1,0,0,0,1,0,0,0,1};
};

struct AssetMaterial {
    enum class PixelKind : std::size_t {
        BaseColor,Normal,MetallicRoughness,SpecularEmissive,StyleMask,Matcap,HairData,
        FaceSdf,ShadowColorLut,ProjectedParameters,ProjectedLine,OutlineMask,Transmission,Count
    };
    struct BlendDepth {
        enum class Compare : std::uint8_t { Less,LessOrEqual };
        bool present=false,write=false;
        Compare compare=Compare::Less;
    } blendDepth;
    struct MaterialStencil {
        enum class Test : std::uint8_t { Never, Less, Equal, LessOrEqual, Greater, NotEqual, GreaterOrEqual, Always };
        enum class Operation : std::uint8_t { Keep, Zero, Replace, IncrementClamp, DecrementClamp, Invert, IncrementWrap, DecrementWrap };
        enum class Depth : std::uint8_t { Less, LessOrEqual, Always };
        bool enabled = false, depthWrite = false;
        Test compare = Test::Always;
        Operation pass = Operation::Keep, fail = Operation::Keep, depthFail = Operation::Keep;
        Depth depthCompare = Depth::Less;
        std::uint8_t reference = 0, readMask = 255, writeMask = 255;
        std::uint16_t queue = 3000;
        bool operator==(const MaterialStencil& other) const noexcept {
            return enabled == other.enabled && depthWrite == other.depthWrite && compare == other.compare
                && pass == other.pass && fail == other.fail && depthFail == other.depthFail
                && depthCompare == other.depthCompare && reference == other.reference && readMask == other.readMask
                && writeMask == other.writeMask && queue == other.queue;
        }
    } materialStencil;
    enum class MultiplyReceiver : std::uint8_t { Unrestricted, Eye, Face };
    MultiplyReceiver multiplyReceiver = MultiplyReceiver::Unrestricted;
    bool multiplyDepthPrepass = false;
    float multiplyCoverageScale = 1.F;
    azurerender::UnlitTextureLayers unlitTextureLayers;
    enum class CharacterVisibility : std::uint8_t { SceneVisibility,MainLightShadow,ObjectShadow,One };
    std::array<unsigned,9> authoredMipLevels{};
    std::array<azurerender::TextureImportSettings,9> textureSettings=[] {
        std::array<azurerender::TextureImportSettings,9> result;
        const char* usage[]={"albedo","normal","roughness","emissive","mask","albedo","packed-normal","linear","albedo"};
        for(std::size_t slot=0;slot<result.size();++slot) {
            result[slot].usage=usage[slot];
            result[slot].colorSpace=slot==0||slot==3||slot==5||slot==8?"srgb":"linear";
        }
        result[8].mipPolicy="none";result[8].wrapU=result[8].wrapV="clamp";result[8].anisotropy=1;
        return result;
    }();
    std::string name = "FallbackMaterial";
    std::string slotId;
    AssetMaterialClass materialClass = AssetMaterialClass::Generic;
    std::uint32_t materialFeatures = MaterialFeatureNeutralFallback;
    std::uint32_t materialProfileVersion = 1;
    bool materialProfileExplicit = false;
    float radianceScale = 1.0F;
    struct AngelRing {
        float strength = 0.F, width = .14F, elevation = .28F, anisotropy = .6F;
        std::array<float,3> color{1.F,1.F,1.F};
    };
    struct SoftShadow {
        float strength = 0.F, width = .2F, threshold = .1F, occlusion = 1.F;
        std::array<float,3> color{.55F,.5F,.6F};
    };
    std::optional<AngelRing> angelRing;
    std::optional<SoftShadow> softShadow;
    std::shared_ptr<const azurerender::StylizedToon> stylizedToon;
    std::shared_ptr<const azurerender::EnvironmentUnlit> environmentUnlit;
    azurerender::MaterialDisplayTransform displayTransform=azurerender::MaterialDisplayTransform::Scene;
    struct ColorAdjustment {
        bool present=false;
        float brightness=1.F,contrast=1.F,saturation=1.F;
        std::array<float,4> tint{1.F,1.F,1.F,0.F};
        std::array<float,3> rimColor{};
        float rimIntensity=0.F,rimWidth=0.F;
    } colorAdjustment;
    azurerender::MaterialEnvironmentLighting environmentLighting;
    azurerender::MaterialMainLightShadow mainLightShadow=azurerender::MaterialMainLightShadow::Scene;
    using CoverageTexture=azurerender::MaterialCoverageTexture;
    CoverageTexture coverageTexture;
    bool sampledReferenceNormal=false;
    enum class ReferenceDepthStencil { Ordinary, Protect, Respect };
    ReferenceDepthStencil referenceDepthStencil = ReferenceDepthStencil::Ordinary;
    std::vector<std::uint8_t> baseColorPixels;
    std::uint32_t baseColorWidth = 0;
    std::uint32_t baseColorHeight = 0;
    // Explicit provenance keeps authored neutral maps distinct from fallback pixels.
    bool normalTexturePresent = true;
    // An engaged value selects signed XY reconstruction after texture filtering.
    std::optional<float> normalXYDeadZone;
    std::vector<std::uint8_t> normalPixels;
    std::uint32_t normalWidth = 0;
    std::uint32_t normalHeight = 0;
    std::vector<std::uint8_t> metallicRoughnessPixels;
    std::uint32_t metallicRoughnessWidth = 0;
    std::uint32_t metallicRoughnessHeight = 0;
    std::vector<std::uint8_t> specularEmissivePixels;
    std::uint32_t specularEmissiveWidth = 0;
    std::uint32_t specularEmissiveHeight = 0;
    std::vector<std::uint8_t> styleMaskPixels;
    std::uint32_t styleMaskWidth = 0;
    std::uint32_t styleMaskHeight = 0;
    bool styleMaskTexturePresent = false;
    struct Lightmap {
        std::array<float,4> scaleOffset{1,1,0,0};
        float intensity = 1;
    };
    std::optional<Lightmap> lightmap;
    std::vector<std::uint8_t> matcapPixels;
    std::uint32_t matcapWidth = 0;
    std::uint32_t matcapHeight = 0;
    std::vector<std::uint8_t> hairDataPixels;
    std::uint32_t hairDataWidth = 0;
    std::uint32_t hairDataHeight = 0;
    // Horizontal blue-slice strip: width = height squared, sRGB encoded.
    std::vector<std::uint8_t> shadowColorLutPixels{255,255,255,255};
    std::uint32_t shadowColorLutWidth=1,shadowColorLutHeight=1;
    float transmission=0,ior=1.5F,thickness=0,attenuationDistance=0;
    std::array<float,3> attenuationColor{1,1,1};
    std::vector<std::uint8_t> transmissionPixels{255,255,255,255};
    std::uint32_t transmissionWidth=1,transmissionHeight=1;
    float emissiveStrength = 0.0F;
    std::array<float, 4> aoColor{1.0F, 1.0F, 1.0F, 0.0F};
    std::array<float, 4> lamShadowColor{1.0F, 1.0F, 1.0F, 0.0F};
    std::array<float, 4> matcapColor{1.0F, 1.0F, 1.0F, 0.0F};
    std::array<float, 4> hairParameters{64.0F, 0.15F, 4.0F, 0.0F};
    std::array<float,4> hairViewParameters{0,0,0,1};
    struct ProjectedHairRamp {
        enum class SurfaceResponse : std::uint8_t { Layered, StrandDiffuse };
        bool present=false;
        AssetMaterialFrame frame;
        bool virtualLight=false;
        float virtualBlend=1,objectGain=1;
        struct SpecularLine {
            bool present=false;
            bool mainDiffuse=false;
            float frequency=1,strandShift=0,range=1,depth=0,alternation=1,saturation=1;
            std::array<float,4> uvTransform{1,1,0,0};
            std::vector<std::uint8_t> pixels;
            std::uint32_t width=0,height=0;
        } line;
        float primaryShift=0,secondaryShift=0,intensity=1,secondaryRange=.5F;
        float edgeFade=1,specularNormalScale=1,directionX=0,surfaceNormalScale=1;
        std::array<float,3> secondaryColor{1,1,1};
        SurfaceResponse surfaceResponse=SurfaceResponse::Layered;
        float diffuseScale=1;
        float tangentSign=1;
        bool materialSnapshotNormal=false;
        bool axisDiagonalPrimaryTextureFootprint=false;
        struct Lighting {
            bool present=false,transparentHighlights=false,mainBrightnessSaturation=false;
            float shadowBrightness=1,shadowSaturation=1,shadowScale=1;
            std::array<float,3> ambientColor{1,1,1},mainColor{1,1,1};
            CharacterVisibility characterVisibility=CharacterVisibility::One;
        } lighting;
        // Column-major source object axes expressed in the asset frame.
        std::array<float,9> objectBasis{1,0,0,0,1,0,0,0,1};
        std::vector<std::uint8_t> parameterPixels;
        std::uint32_t parameterWidth=0,parameterHeight=0;
    } projectedHairRamp;
    struct OutlineSurface {
        enum class NormalSource : std::uint8_t { Geometry,TangentUv1,TangentOctahedralUv1 };
        bool present=false,depthPrepass=false;
        bool projectSurface=false;
        bool maskInstanceInterior=true;
        NormalSource normalSource=NormalSource::Geometry;
        float width=.5F,minimumPixels=.5F,depthOffset=0;
        std::optional<float> baseColorSaturation;
        std::array<float,4> uvScaleOffset{1,1,0,0};
        std::array<float,3> color{.018F,.028F,.042F};
        std::vector<std::uint8_t> maskPixels{255,0,0,255};
        std::uint32_t maskWidth=1,maskHeight=1;
    } outlineSurface;
    struct EyeSurface {
        bool present=false;
        bool nprLighting=false;
        AssetMaterialFrame mainRampFrame;
        float shadowScale=1;
        std::array<float,3> ambientColor{1,1,1},mainColor{1,1,1};
        float parallaxScale=0,matcapNormalScale=0,alphaPremultiply=0,matcapShadowFloor=0;
        std::array<float,3> highlightColor{},scatteringColor{},directWeights{};
        std::array<float,4> matcapColor{},uvScaleOffset{1,1,0,0};
        // Lighting uses either authored Lambert lights or the shared NPR frame.
    } eyeSurface;
    struct NprDiffuse {
        enum class IndirectNormal : std::uint8_t { Surface, WorldHorizontal, FaceFrameRadialHorizontal };
        bool present=false;
        float shadowScale=1;
        enum class ShadowMask : std::uint8_t { None,StyleMaskGb,One };
        ShadowMask shadowMask=ShadowMask::None;
        enum class BaseAo : std::uint8_t { One,AlbedoAlpha,MetallicRoughnessRed };
        BaseAo baseAo=BaseAo::One;
        IndirectNormal indirectNormal=IndirectNormal::Surface;
        bool radialLightingNormal=false;
        bool screenLightingNormal=false;
        bool transparentHighlights=false;
        struct Lighting {
            bool present=false;
            std::array<float,3> ambientColor{1,1,1},mainColor{1,1,1};
        } lighting;
        enum class RimResponse : std::uint8_t { ScreenDepth,ViewFacing,FaceMasked };
        RimResponse rimResponse=RimResponse::ScreenDepth;
        struct RimOrigin {
            bool present=false;
            std::uint32_t node=0;
            std::string nodeName;
        } rimOrigin;
        struct ViewTint {
            bool present=false;
            float scale=0;
            std::array<float,3> color{1,1,1};
            bool faceMask=false;
            float geometryScale=1;
        } viewTint;
        struct MainRamp {
            bool present=false;
            float bias=0;
        } mainRamp;
        using CharacterVisibility=AssetMaterial::CharacterVisibility;
        CharacterVisibility characterVisibility=CharacterVisibility::SceneVisibility;
        float localDiffuseFloorScale=1;
        bool localDiffuseIndirectNormal=false;
        // A positive maximum opts into a shared scene-light shadow band.
        struct SceneBands {
            float minimum=0.F,maximum=0.F,unlitMix=0.F,additionalWeight=0.F;
        } sceneBands;
        using RampComposition=azurerender::NprRampComposition;
        RampComposition rampComposition=RampComposition::MaskVisibility;
        float shadowSaturation=1;
        bool mainBrightnessSaturation=false;
    } nprDiffuse;
    struct SpecularInput {
        enum class Source : std::uint8_t { EmissiveAlpha, MetallicRoughnessAlpha };
        bool present=false;
        Source source=Source::EmissiveAlpha;
        float scale=1;
    } specularInput;
    struct SpecularRamp {
        bool present=false,flipV=false;
        float iridescence=0;
    } specularRamp;
    // toon, shadow tint, specular, rim
    std::array<float, 4> styleParameters{1.0F, 1.0F, 1.0F, 1.0F};
    // outline, hair highlight, emissive, face overlay
    std::array<float, 4> featureParameters{1.0F, 1.0F, 1.0F, 1.0F};
    AssetFaceSdfProfile faceSdf;
    float showcasePlatform = 0.0F;
    AssetAlphaMode alphaMode = AssetAlphaMode::Opaque;
    float alphaCutoff = 0.5F;
    bool doubleSided = false;
    bool geometricReferenceNormal = false;
    bool hairPointMipReferenceNormal = false;
    std::array<std::shared_ptr<const azurerender::ImmutableBytes>,static_cast<std::size_t>(PixelKind::Count)> preparedPixels{};
};

inline bool usesLinearPointMipSampling(const azurerender::TextureImportSettings& settings) {
    using Settings = azurerender::TextureImportSettings;
    return settings.filter == "linear" && (settings.magFilter == Settings::MagFilter::Linear
        || settings.magFilter == Settings::MagFilter::MatchFilter)
        && settings.mipFilter == Settings::MipFilter::Nearest && settings.anisotropy == 1.F
        && settings.mipPolicy != "none";
}

inline void validateProjectedHairPrimaryTextureFootprint(const AssetMaterial& material) {
    const auto& hair = material.projectedHairRamp;
    if (!hair.axisDiagonalPrimaryTextureFootprint) return;
    if (!hair.present || material.materialClass != AssetMaterialClass::Hair || material.materialProfileVersion != 2
        || (material.materialFeatures & MaterialFeatureMirroredCoarseUv) == 0
        || material.alphaMode == AssetAlphaMode::Blend)
        throw std::invalid_argument("projectedRamp.primaryTextureFootprint requires version two hair with mirrored-coarse-uv");
    for (const unsigned slot : {0U, 6U, 7U}) {
        if (!usesLinearPointMipSampling(material.textureSettings[slot]))
            throw std::invalid_argument("projectedRamp.primaryTextureFootprint requires linear filtering, nearest mip and anisotropy one");
    }
}

inline void validateProjectedHairReferenceRasterGrid(const AssetMaterial& material) {
    if ((material.materialFeatures & MaterialFeatureHairReferenceRasterGrid) == 0) return;
    constexpr auto required = MaterialFeatureHairAnisotropy | MaterialFeatureHairProjectedRamp | MaterialFeatureMirroredCoarseUv;
    if (!material.projectedHairRamp.present || material.materialClass != AssetMaterialClass::Hair
        || material.materialProfileVersion != 2 || (material.materialFeatures & required) != required
        || material.alphaMode == AssetAlphaMode::Blend)
        throw std::invalid_argument("projectedRamp.referenceRasterGrid requires version two hair with mirrored-coarse-uv and opaque or mask alpha");
}

inline void validateHairPointMipReferenceNormal(const AssetMaterial& material) {
    if (!material.hairPointMipReferenceNormal) return;
    if (material.materialProfileVersion != 2 || material.materialClass != AssetMaterialClass::Hair
        || !material.projectedHairRamp.present || !material.projectedHairRamp.materialSnapshotNormal
        || material.alphaMode == AssetAlphaMode::Blend)
        throw std::invalid_argument("hair-point-mip referenceNormal requires a version two hair receiver with material-normal-rg");
    if (!usesLinearPointMipSampling(material.textureSettings[1]))
        throw std::invalid_argument("hair-point-mip referenceNormal requires linear filtering, nearest mip and anisotropy one");
}

inline void validateMaterialCoverage(const AssetMaterial& material) {
    azurerender::validateMaterialCoverageTexture(material.coverageTexture,material.materialProfileVersion,material.alphaMode==AssetAlphaMode::Mask,
        material.materialClass==AssetMaterialClass::Generic||material.materialClass==AssetMaterialClass::Fabric||material.materialClass==AssetMaterialClass::Hair,
        material.unlitTextureLayers.present||material.eyeSurface.present||material.faceSdf.present
        ||material.specularInput.source==AssetMaterial::SpecularInput::Source::MetallicRoughnessAlpha
        ||material.nprDiffuse.baseAo==AssetMaterial::NprDiffuse::BaseAo::MetallicRoughnessRed);
    if(material.coverageTexture.present!=((material.materialFeatures&MaterialFeatureIndependentCoverage)!=0))
        throw std::invalid_argument("coverageTexture feature ownership is inconsistent");
    if(material.coverageTexture.present&&(!material.metallicRoughnessWidth||!material.metallicRoughnessHeight
        ||material.textureSettings[2].colorSpace!="linear"))
        throw std::invalid_argument("coverageTexture requires a complete linear image");
    const bool ellipse=material.coverageTexture.lodPolicy==AssetMaterial::CoverageTexture::LodPolicy::EllipseMajor;
    if(ellipse!=((material.materialFeatures&MaterialFeatureEllipseMajorCoverage)!=0))
        throw std::invalid_argument("coverageTexture LOD policy ownership is inconsistent");
    if(ellipse){
        const auto& sampler=material.textureSettings[2];
        using Settings=azurerender::TextureImportSettings;
        if((material.materialFeatures&MaterialFeatureMirroredCoarseUv)==0)
            throw std::invalid_argument("coverageTexture ellipse-major requires mirrored-coarse-uv");
        if(sampler.filter!="linear"||(sampler.magFilter!=Settings::MagFilter::Linear
            &&sampler.magFilter!=Settings::MagFilter::MatchFilter)
            ||sampler.mipFilter!=Settings::MipFilter::Nearest||sampler.anisotropy!=1.0F
            ||sampler.mipPolicy!="generate")
            throw std::invalid_argument("coverageTexture ellipse-major requires linear filtering, nearest mip, anisotropy one and a mip chain");
    }
}

struct AssetPrimitive {
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t materialIndex = 0;
    std::array<float, 3> center{};
    std::uint32_t nodeIndex = std::numeric_limits<std::uint32_t>::max();
    bool hasTexcoord1=false;
    // A primitive can remain visible and receive light without blocking it.
    bool castsShadows = true;
};

struct AssetNode {
    std::string name;
    std::int32_t parent = -1;
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0.0F, 0.0F, 0.0F, 1.0F};
    std::array<float, 3> scale{1.0F, 1.0F, 1.0F};
    std::array<float, 16> localMatrix{};
    bool usesMatrix = false;
    float opacity = 1.0F;
};

enum class AssetAnimationPath : std::uint32_t {
    Translation,
    Rotation,
    Scale,
    Weights,
    Opacity,
};

enum class AssetAnimationInterpolation : std::uint32_t {
    Step,
    Linear,
    CubicSpline,
};

struct AssetAnimationSampler {
    std::vector<float> inputTimes;
    std::vector<std::array<float, 4>> outputValues;
    AssetAnimationInterpolation interpolation =
        AssetAnimationInterpolation::Linear;
    AnimationCurve curve;
};

struct AssetAnimationChannel {
    std::uint32_t samplerIndex = 0;
    std::uint32_t nodeIndex = 0;
    AssetAnimationPath path = AssetAnimationPath::Translation;
};

struct AssetAnimation {
    std::string name;
    std::vector<AssetAnimationSampler> samplers;
    std::vector<AssetAnimationChannel> channels;
    float startTime = 0.0F;
    float endTime = 0.0F;
};

struct OzzSkeletonBinding;
struct LoadedAsset {
    std::vector<AssetVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<AssetMaterial> materials;
    std::vector<AssetPrimitive> primitives;
    std::array<float, 3> boundsMin{};
    std::array<float, 3> boundsMax{};
    std::vector<AssetNode> nodes;
    std::vector<std::uint32_t> jointNodes;
    std::vector<std::array<float, 16>> inverseBindMatrices;
    std::vector<std::array<float, 16>> jointMatrices;
    std::vector<AssetAnimation> animations;
    std::vector<std::array<float, 16>> nodeWorldMatrices;
    bool hasSkin = false;
    std::uint32_t morphTargetCount = 0;
    std::vector<MorphTargetRange> morphRanges;
    std::vector<MorphWeightState> defaultMorphWeights;
    // Optional standard UV1 stream, indexed like vertices. Consumers declare
    // their interpretation; the base vertex/skinning ABI remains unchanged.
    std::vector<std::array<float,2>> texcoord1;
    // Optional linear RGBA, indexed like vertices; absent primitives use white.
    std::vector<std::array<float,4>> vertexColors;
    std::shared_ptr<const OzzSkeletonBinding> ozzSkeleton;
};

[[nodiscard]] LoadedAsset loadGltfAsset(const std::string& path);
[[nodiscard]] LoadedAsset loadGltfAsset(const std::string& path,bool& selfContained);
void validateOutlineMaterialInputs(const LoadedAsset& asset);
void validateLightmapInputs(const LoadedAsset& asset);
struct AssetImage {std::vector<std::uint8_t> pixels;std::uint32_t width=0,height=0;std::vector<std::string> losses;std::vector<azurerender::ImageMipLevel> mipLevels;std::string sourceCompression;};
[[nodiscard]] AssetImage loadAssetImage(const std::string& path);
// Candidate validation consumes embedded data without filesystem access.
[[nodiscard]] LoadedAsset loadEmbeddedGltfAsset(const std::string& bytes,bool binary=false);
// Material-only documents share the glTF decoder and embedded-resource boundary.
// Optional raw import settings are indexed by source image; null entries use role defaults.
[[nodiscard]] std::vector<AssetMaterial> loadEmbeddedGltfMaterials(const std::string& bytes,bool binary=false,
    const std::vector<nlohmann::json>& imageSettings={});
[[nodiscard]] const char* assetMaterialClassName(AssetMaterialClass value);
struct AssetNodePose {
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    std::array<float, 3> scale{1, 1, 1};
    float opacity = 1.0F;
};
struct AssetPose {
    std::vector<AssetNodePose> local;
    std::vector<std::array<float, 16>> nodeWorldMatrices;
    std::vector<std::array<float, 16>> jointMatrices;
    std::vector<MorphWeightState> morphWeights;
    std::vector<float> nodeWorldOpacities;
};
// Immutable clip snapshot, bound to one loaded resource. Rebuild on reload.
class PreparedAssetAnimations {
public:
    explicit PreparedAssetAnimations(const LoadedAsset& asset);
private:
    const LoadedAsset* source_;
    std::vector<AssetAnimation> animations_;
    std::vector<std::vector<std::optional<PreparedAnimationCurve>>> curves_;
    const AssetAnimation& animation(const LoadedAsset& asset,std::size_t index) const;
    friend AssetPose sampleLocalAnimationPose(const LoadedAsset&,std::size_t,float,bool,const PreparedAssetAnimations*);
    friend AssetPose sampleAnimationBlend(const LoadedAsset&,const std::vector<azurerender::AnimationClipSample>&,const PreparedAssetAnimations*);
};
[[nodiscard]] AssetPose bindAnimationPose(const LoadedAsset& asset);
void resolveAssetPose(const LoadedAsset& asset,AssetPose& pose);
[[nodiscard]] AssetPose sampleAnimationPose(const LoadedAsset& asset, std::size_t animationIndex, float time, bool loop = true, const PreparedAssetAnimations* prepared = nullptr);
[[nodiscard]] AssetPose blendAnimationPoses(const LoadedAsset& asset, const AssetPose& from, const AssetPose& to, float weight);
[[nodiscard]] AssetPose sampleAnimationBlend(const LoadedAsset& asset,
    const std::vector<azurerender::AnimationClipSample>& samples, const PreparedAssetAnimations* prepared = nullptr);
void sampleAnimation(
    const LoadedAsset& asset,
    std::size_t animationIndex,
    float time,
    std::vector<std::array<float, 16>>& jointMatrices);
