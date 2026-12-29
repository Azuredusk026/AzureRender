#pragma once
#include "assets/GltfLoader.hpp"
#include <cstdint>
#include <string>
#include <stdexcept>
#include <vector>
#include <utility>
#include <string_view>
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
        &&(material.unlitTextureLayers.submission==UnlitTextureLayers::Submission::ProjectedHistory
            ||material.unlitTextureLayers.submission==UnlitTextureLayers::Submission::ProjectedReflection);
}

// A shared attachment is eligible on the first frame only if every
// participant permits current sampling. Legacy layers remain history-only.
inline bool currentProjectedLayer(const std::vector<LoadedAsset>& assets) noexcept {
    bool found=false;
    for(const auto& asset:assets) for(const auto& material:asset.materials) {
        if(!projectedHistoryOverlay(material)) continue;
        if(material.unlitTextureLayers.submission!=UnlitTextureLayers::Submission::ProjectedReflection)
            return false;
        found=true;
    }
    return found;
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
        &&!material.stylizedToon&&!material.colorAdjustment.present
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
// Pixel lighting is only valid when no material, coverage or opacity test
// can discard an individual sample. Preserve the sample-rate skin, hair,
// eye and transparent shading paths, including shader-dependent masks.
inline bool canShareMsaaLighting(const AssetMaterial& m, float opacity) noexcept {
    if (!fullyCoveredClassMaterial(m, opacity) || m.coverageTexture.present) return false;
    switch (m.materialClass) {
    case AssetMaterialClass::Generic:
    case AssetMaterialClass::Fabric:
    case AssetMaterialClass::Metal:
    case AssetMaterialClass::Emissive:
    case AssetMaterialClass::Showcase:
        break;
    default: return false;
    }
    constexpr auto blocked = MaterialFeatureOverlay | MaterialFeatureBrowOverlay
        | MaterialFeatureIndependentCoverage | MaterialFeatureHairAnisotropy | MaterialFeatureSceneRefraction
        | MaterialFeatureHairProjectedRamp | MaterialFeatureEyeRadialSurface | MaterialFeatureFaceSdfEligible;
    return (m.materialFeatures & blocked) == 0;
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
    if (m.materialProfileVersion != 2 || m.unlitTextureLayers.present || m.stylizedToon ||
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
// The directory and texture binding mode come from the existing main color
// module. A covered pass never substitutes for a snapshot or a coverage pass.
inline std::string sharedLightingFragment(std::string file) {
    const auto slash = file.find_last_of("/\\");
    const auto name = slash == std::string::npos ? 0 : slash + 1;
    auto remaining = std::string_view(file).substr(name);
    const auto accept = [&](std::string_view part) {
        if (remaining.substr(0, part.size()) != part) return false;
        remaining.remove_prefix(part.size());
        return true;
    };
    if (!accept("mesh")) throw std::invalid_argument("Expected a mesh color program");
    accept("_object");
    accept("_bindless");
    const auto token = file.size() - remaining.size();
    if (!accept("_samples")) throw std::invalid_argument("Expected a multisampled color program");
    accept("_clipmap");
    accept("_field");
    if (remaining != ".frag.spv") throw std::invalid_argument("Unsupported shared lighting variant");
    file.erase(token, 8);
    auto result = sceneFragmentVariant(std::move(file), false, false, false, false, false, true);
    result.insert(result.size() - 9, "_shared");
    return result;
}
inline bool isSharedLightingFragment(const std::string& file) noexcept {
    constexpr std::string_view suffix = "_early_shared.frag.spv";
    return file.size() >= suffix.size() && file.compare(file.size() - suffix.size(), suffix.size(), suffix) == 0;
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
