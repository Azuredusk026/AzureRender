#pragma once
#include "assets/GltfLoader.hpp"
#include <cstdint>
#include <string>
#include <stdexcept>
namespace azurerender {
inline bool opaqueSurfaceOverlay(const AssetMaterial& material) noexcept {
    return material.unlitTextureLayers.present
        &&material.unlitTextureLayers.submission==UnlitTextureLayers::Submission::OpaqueOverlay;
}
inline bool mainOnlyOpaqueMaterial(const AssetMaterial& material,bool ssrComputed) noexcept {
    if(material.alphaMode==AssetAlphaMode::Blend)return false;
    if(material.materialClass==AssetMaterialClass::Overlay)return true;
    if(material.nprDiffuse.screenLightingNormal)return true;
    if(material.materialStencil.enabled)return true;
    if((material.materialFeatures&(MaterialFeatureSceneTint|MaterialFeatureMultiplyComposite))!=0)return true;
    if(ssrComputed&&material.colorAdjustment.present
        &&(material.colorAdjustment.brightness!=1.0F||material.colorAdjustment.contrast!=1.0F
            ||material.colorAdjustment.saturation!=1.0F||material.colorAdjustment.tint[3]!=0.0F)
        &&material.environmentLighting.reflection==MaterialEnvironmentSource::Scene
        &&!material.environmentLighting.reflectionLayer.has_value())
        return true;
    return false;
}
inline bool projectedHistoryOverlay(const AssetMaterial& material) noexcept {
    return material.unlitTextureLayers.present
        &&material.unlitTextureLayers.submission==UnlitTextureLayers::Submission::ProjectedHistory;
}
// Matches shadow.frag priority: geometry coverage precedes alpha policies.
inline bool fullyCoveredShadow(const AssetMaterial& material,float nodeOpacity) noexcept {
    return nodeOpacity==1.F&&((material.materialFeatures&MaterialFeatureGeometryShadow)!=0
        ||(material.alphaMode==AssetAlphaMode::Opaque
            &&(material.materialFeatures&MaterialFeatureSqrtAlphaShadow)==0));
}
// character_depth.frag only clips opaque prefill through node opacity.
inline bool fullyCoveredPrefill(const AssetMaterial& material,float nodeOpacity) noexcept {
    return material.alphaMode==AssetAlphaMode::Opaque&&nodeOpacity==1.F;
}
// Cull policy and authored front-face orientation are independent.
inline constexpr unsigned surfaceFacingIndex(bool doubleSided,bool mirrored) noexcept {
    return (doubleSided?2U:0U)+(mirrored?1U:0U);
}
// Plain PBR with optional emission/neutral bits shares one bounded fast path.
inline bool ordinaryOpaqueMaterial(const AssetMaterial& material) noexcept {
    return material.materialClass==AssetMaterialClass::Generic&&material.alphaMode==AssetAlphaMode::Opaque
        &&!material.colorAdjustment.present
        &&(material.materialFeatures&~std::uint32_t{MaterialFeatureNeutralFallback|MaterialFeatureEmissiveMask})==0;
}
inline bool fullyCoveredOrdinaryMaterial(const AssetMaterial& material,float nodeOpacity) noexcept {
    return ordinaryOpaqueMaterial(material)&&nodeOpacity==1.F;
}
// mesh.frag clips opaque color only for node fade or screen-normal snapshots.
// Integral, composite and overlay programs retain their own submission rules.
inline bool fullyCoveredClassMaterial(const AssetMaterial& material,float nodeOpacity) noexcept {
    return material.alphaMode==AssetAlphaMode::Opaque&&nodeOpacity==1.F
        &&!material.nprDiffuse.screenLightingNormal&&!opaqueSurfaceOverlay(material)
        &&(material.materialFeatures&(MaterialFeatureHairPixelIntegral|MaterialFeatureSceneTint|MaterialFeatureMultiplyComposite|MaterialFeatureMirroredCoarseUv))==0;
}
struct MaterialFeatureSpecialization {
    std::uint32_t fixedMask=0,fixedValue=0;
    [[nodiscard]] constexpr bool matches(std::uint32_t features) const noexcept {
        return (features&fixedMask)==fixedValue;
    }
};
// Empty sets (intersection=~0, union=0) retain the fully dynamic policy.
// The view's temporal sampling and coverage bits are never specialized.
[[nodiscard]] inline constexpr MaterialFeatureSpecialization fixedMaterialFeatures(
    std::uint32_t intersection,std::uint32_t combined) noexcept {
    const auto mask=~(intersection^combined)&std::uint32_t{0x3fffffffU};
    return {mask,intersection&mask};
}
inline bool integralMaterialProgram(const std::string& path) noexcept {
    const auto separator=path.find_last_of("/\\");
    return path.find("_integral",separator==std::string::npos?0:separator+1)!=std::string::npos;
}
inline bool extendedMaterialLighting(const AssetMaterial& material) noexcept {
    return material.colorAdjustment.present||material.faceSdf.highlight.present||material.nprDiffuse.mainBrightnessSaturation
        ||material.nprDiffuse.viewTint.faceMask||material.nprDiffuse.localDiffuseIndirectNormal
        ||material.environmentLighting.diffuse!=MaterialEnvironmentSource::Scene
        ||material.environmentLighting.reflection!=MaterialEnvironmentSource::Scene
        ||material.environmentLighting.fittedSpecular||material.environmentLighting.reflectionLayer.has_value()
        ||material.mainLightShadow!=MaterialMainLightShadow::Scene
        ||(material.nprDiffuse.present&&(material.nprDiffuse.rampComposition!=NprRampComposition::MaskVisibility
            ||material.nprDiffuse.rimResponse==AssetMaterial::NprDiffuse::RimResponse::FaceMasked));
}
inline bool opaqueRadianceMaterial(const AssetMaterial& material, float opacity) noexcept {
    return fullyCoveredOrdinaryMaterial(material,opacity) && !extendedMaterialLighting(material)
        && !material.coverageTexture.present && !material.blendDepth.present
        && !material.unlitTextureLayers.present && !material.outlineSurface.projectSurface;
}
// Explicit lit BLEND has no alpha cutoff or node-coverage discard. Only the
// ordinary, single-sample material programs can use unchanged fragment depth.
inline bool earlyDepthWritingBlendMaterial(const AssetMaterial& material) noexcept {
    constexpr std::uint32_t allowed = MaterialFeatureStylizedShadow | MaterialFeatureHairAnisotropy
        | MaterialFeatureEmissiveMask | MaterialFeatureSurfaceAo | MaterialFeatureHairRamp
        | MaterialFeatureShadowColorLut | MaterialFeatureDiffuseRamp | MaterialFeatureSilhouetteOutline
        | MaterialFeatureHairProjectedRamp | MaterialFeatureNprDiffuse | MaterialFeatureExplicitHairFrame
        | MaterialFeatureShadowCoverageMask;
    return material.materialProfileVersion == 2 && material.alphaMode == AssetAlphaMode::Blend
        && (material.materialClass == AssetMaterialClass::Hair || material.materialClass == AssetMaterialClass::Fabric)
        && material.blendDepth.present && material.blendDepth.write
        && !material.coverageTexture.present && !material.unlitTextureLayers.present
        && (material.materialFeatures & ~allowed) == 0;
}

// Match only the shader families with a lighting or a coverage attachment variant.
inline bool specializedLitSurface(const AssetMaterial& m) noexcept {
    if (m.materialProfileVersion != 2 || m.unlitTextureLayers.present ||
        (m.materialFeatures & (MaterialFeatureHairPixelIntegral | MaterialFeatureMirroredCoarseUv |
            MaterialFeatureSceneTint | MaterialFeatureMultiplyComposite)) != 0) return false;
    if (m.materialClass == AssetMaterialClass::Fabric)
        return fullyCoveredClassMaterial(m, 1.F) && !m.coverageTexture.present && extendedMaterialLighting(m);
    return m.materialClass == AssetMaterialClass::Hair && m.alphaMode == AssetAlphaMode::Mask
        && m.coverageTexture.present && !extendedMaterialLighting(m);
}
struct LitSurfaceKey {
    std::uint32_t features, environment, objectShadow;
    bool operator==(const LitSurfaceKey& other) const noexcept {
        return features == other.features && environment == other.environment && objectShadow == other.objectShadow;
    }
};
inline LitSurfaceKey litSurfaceKey(const AssetMaterial& m) {
    return {m.materialFeatures & 0x3fffffffU, materialEnvironmentFlags(m.environmentLighting),
        static_cast<std::uint32_t>(m.mainLightShadow)};
}

inline bool reusableFabric(const AssetMaterial& material, float opacity) noexcept {
    return material.materialClass == AssetMaterialClass::Fabric && opacity == 1.F
        && specializedLitSurface(material) && !material.blendDepth.present
        && !material.outlineSurface.projectSurface
        && !(material.materialFeatures & (MaterialFeatureSceneRefraction | MaterialFeatureOverlay
            | MaterialFeatureBrowOverlay | MaterialFeatureUnlitSurface | MaterialFeatureEyeRadialSurface
            | MaterialFeatureR11G11B10Output | MaterialFeatureIndependentCoverage));
}

inline bool earlyReadOnlyBlendMaterial(const AssetMaterial& material) noexcept {
    const bool refraction = (material.materialFeatures & ~std::uint32_t{MaterialFeatureEmissiveMask}) == MaterialFeatureSceneRefraction;
    const bool emissive = material.materialFeatures == (MaterialFeatureNeutralFallback | MaterialFeatureEmissiveMask)
        && material.doubleSided && material.referenceDepthStencil == AssetMaterial::ReferenceDepthStencil::Ordinary;
    return material.materialClass == AssetMaterialClass::Generic && material.alphaMode == AssetAlphaMode::Blend
        && (refraction || emissive)
        && !material.blendDepth.present
        && !material.unlitTextureLayers.present && !material.coverageTexture.present && !extendedMaterialLighting(material);
}
inline bool earlyRefractionMaterial(const AssetMaterial& material) noexcept {
    return (material.materialFeatures & MaterialFeatureSceneRefraction) != 0 && earlyReadOnlyBlendMaterial(material);
}
// Unlit texture-layer transparent overlays never discard or write depth.
inline bool earlyUnlitBlendMaterial(const AssetMaterial& material) noexcept {
    return material.alphaMode == AssetAlphaMode::Blend
        && (material.materialClass == AssetMaterialClass::Generic || material.materialClass == AssetMaterialClass::Emissive)
        && material.unlitTextureLayers.present
        && material.unlitTextureLayers.submission == UnlitTextureLayers::Submission::Transparent
        && material.unlitTextureLayers.fogMode == UnlitTextureLayers::FogMode::None
        && !material.materialStencil.enabled
        && !material.blendDepth.present
        && !material.coverageTexture.present
        && (material.materialFeatures & MaterialFeatureUnlitSurface) != 0
        && (material.materialFeatures & MaterialFeatureUnlitTextureLayers) != 0
        && (material.materialFeatures & ~std::uint32_t{0xc1040028U}) == 0;
}
// Extended lit read-only Blend materials (e.g. translucent character cloth/hair)
// never discard or write depth in the single-sample main pass.
inline bool earlyLitReadOnlyBlendMaterial(const AssetMaterial& material) noexcept {
    constexpr std::uint32_t excluded = MaterialFeatureMultiplyComposite | MaterialFeatureSceneTint
        | MaterialFeatureHairPixelIntegral | MaterialFeatureMirroredCoarseUv
        | MaterialFeatureOverlay | MaterialFeatureBrowOverlay | MaterialFeatureEyeRadialSurface;
    return material.alphaMode == AssetAlphaMode::Blend
        && extendedMaterialLighting(material)
        && (material.materialClass == AssetMaterialClass::Fabric || material.materialClass == AssetMaterialClass::Hair
            || material.materialClass == AssetMaterialClass::Skin || material.materialClass == AssetMaterialClass::Generic)
        && !material.blendDepth.present
        && !material.unlitTextureLayers.present
        && !material.coverageTexture.present
        && !material.materialStencil.enabled
        && (material.materialFeatures & excluded) == 0;
}
// Early refraction accepts both emissive and non-emissive glass. View bits stay dynamic.
inline constexpr MaterialFeatureSpecialization refractionBlendFeatures() noexcept {
    return fixedMaterialFeatures(MaterialFeatureSceneRefraction, MaterialFeatureSceneRefraction | MaterialFeatureEmissiveMask);
}
inline std::string sceneFragmentVariant(std::string file,bool multisampled,bool clipmap,bool field=false,bool lighting=false,bool coverage=false,bool earlyDepth=false){
    auto at=file.rfind(".frag.spv");
    if(at==std::string::npos||at+9!=file.size())throw std::invalid_argument("Expected a fragment SPIR-V program");
    if(multisampled){file.insert(at,"_samples");at+=8;}
    if(clipmap){file.insert(at,"_clipmap");at+=8;}
    if(field){file.insert(at,"_field");at+=6;}
    if(earlyDepth){file.insert(at,"_early");at+=6;}
    if(lighting){file.insert(at,"_lighting");at+=9;}
    if(coverage)file.insert(at,"_coverage");
    return file;
}
// Auxiliary lighting and coverage evaluate their own complete shadow result.
inline std::string materialFallbackFragment(std::string file,bool lighting,bool coverage){
    const auto end=file.rfind(".frag.spv");
    if(end==std::string::npos||end+9!=file.size())throw std::invalid_argument("Expected a fragment SPIR-V program");
    for(const std::string suffix:{"_shadow_history","_radiance_fast_stats","_radiance_stats","_radiance_fast","_radiance"})
        if(end>=suffix.size()&&file.compare(end-suffix.size(),suffix.size(),suffix)==0){
            file.erase(end-suffix.size(),suffix.size());break;
        }
    return sceneFragmentVariant(file,false,false,false,lighting,coverage);
}
}
