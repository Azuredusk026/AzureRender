#include "render/MaterialPipelinePolicy.hpp"
#include "render/scene_passes/SceneSurfaceDemand.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace azurerender;

namespace {
void checkSurfaceDemand() {
    {
        std::vector<LoadedAsset> assets(1);
        AssetMaterial layer;
        layer.alphaMode=AssetAlphaMode::Blend;
        layer.unlitTextureLayers.present=true;
        layer.unlitTextureLayers.submission=UnlitTextureLayers::Submission::ProjectedReflection;
        assets[0].materials.push_back(layer);
        SceneSurfaceDemand active;
        active.include(assets[0]);
        if (!currentProjectedLayer(assets) || active.history.size()!=1 || opaqueSurfaceOverlay(layer))
            throw std::runtime_error("Current and previous radiance require a transparent reflection pass");
        layer.unlitTextureLayers.submission=UnlitTextureLayers::Submission::ProjectedHistory;
        assets[0].materials.push_back(layer);
        if (currentProjectedLayer(assets) || currentProjectedLayer({}))
            throw std::runtime_error("Empty or mixed reflection layers must not supply current radiance");
    }
    SceneSurfaceDemand demand;
    LoadedAsset base;
    AssetMaterial tint;
    tint.materialFeatures = MaterialFeatureSceneTint | MaterialFeatureMultiplyComposite;
    tint.multiplyDepthPrepass = true;
    tint.materialStencil.enabled = true;
    tint.outlineSurface.present = tint.outlineSurface.projectSurface = true;
    base.materials = {tint, tint};
    demand.include(base);
    if (!demand.sceneTint || !demand.multiply || !demand.multiplyDepth || !demand.projectedSurface ||
        demand.stencils.size() != 1 || demand.blendClass || demand.blend || demand.displayMask)
        throw std::runtime_error("Opaque demand leaked into transparent program selection");

    AssetMaterial layer;
    layer.displayTransform = MaterialDisplayTransform::Linear;
    layer.alphaMode = AssetAlphaMode::Blend;
    layer.materialFeatures = MaterialFeatureUnlitSurface | MaterialFeatureUnlitTextureLayers;
    layer.unlitTextureLayers.present = true;
    layer.unlitTextureLayers.useVertexColor = true;
    layer.unlitTextureLayers.composite = UnlitTextureLayers::Composite::Additive;
    layer.unlitTextureLayers.depthCompare = UnlitTextureLayers::DepthCompare::LessOrEqual;
    LoadedAsset effects;
    effects.vertexColors.emplace_back();
    effects.materials = {layer, layer};
    demand.include(effects);
    if (!demand.displayMask || !demand.vertexColorBlend || demand.blend || !demand.vertexColorAdditive ||
        demand.earlyUnlit.size() != 1 || !demand.earlyUnlit.count({true, true, true}) ||
        demand.blendClass != static_cast<unsigned>(layer.materialClass))
        throw std::runtime_error("Duplicate colored layers need one early additive program");

    layer.unlitTextureLayers.submission = UnlitTextureLayers::Submission::ProjectedHistory;
    auto overlay = layer;
    overlay.unlitTextureLayers.submission = UnlitTextureLayers::Submission::OpaqueOverlay;
    overlay.materialClass = AssetMaterialClass::Emissive;
    base.materials = {layer, overlay};
    demand.include(base);
    if (demand.blendClass != UINT32_MAX || !demand.blend || !demand.history.count({true, false}) ||
        demand.history.size() != 1 || !demand.overlays.streams[0] || demand.overlays.streams[1] ||
        demand.blendIntersection != layer.materialFeatures || demand.blendUnion != layer.materialFeatures)
        throw std::runtime_error("A mesh without colors must use the plain stream");

    SceneSurfaceDemand refraction;
    AssetMaterial glass;
    glass.doubleSided = true;
    glass.alphaMode = AssetAlphaMode::Blend;
    glass.materialFeatures = MaterialFeatureSceneRefraction;
    base.materials = {glass};
    refraction.include(base);
    if (!refraction.earlyReadOnly || refraction.refraction[0] || !refraction.refraction[1] || refraction.sceneTint)
        throw std::runtime_error("Refraction demand must preserve facing and scene isolation");
}
} // namespace

namespace {
void checkSharedMsaaLighting() {
    AssetMaterial m;
    m.alphaMode = AssetAlphaMode::Opaque;
    for (const auto type : {AssetMaterialClass::Generic, AssetMaterialClass::Metal, AssetMaterialClass::Fabric,
                            AssetMaterialClass::Showcase, AssetMaterialClass::Emissive}) {
        m.materialClass = type;
        if (!canShareMsaaLighting(m, 1.F) || canShareMsaaLighting(m, .999F) ||
            canShareMsaaLighting(m, std::numeric_limits<float>::quiet_NaN()))
            throw std::runtime_error("Shared lighting requires complete opacity");
    }
    for (const auto type : {AssetMaterialClass::Hair, AssetMaterialClass::Skin, AssetMaterialClass::Overlay}) {
        m.materialClass = type;
        if (canShareMsaaLighting(m, 1.F)) throw std::runtime_error("Unexpected shared material class");
    }
    m.materialClass = AssetMaterialClass::Generic;
    for (const auto mode : {AssetAlphaMode::Mask, AssetAlphaMode::Blend}) {
        m.alphaMode = mode;
        if (canShareMsaaLighting(m, 1.F)) throw std::runtime_error("Masked and blended samples require coverage");
    }
    m.alphaMode = AssetAlphaMode::Opaque;
    m.coverageTexture.present = true;
    if (canShareMsaaLighting(m, 1.F)) throw std::runtime_error("Ignored coverage texture");
    m.coverageTexture.present = false;
    m.nprDiffuse.screenLightingNormal = true;
    if (canShareMsaaLighting(m, 1.F)) throw std::runtime_error("Ignored screen-space normals");
    m.nprDiffuse.screenLightingNormal = false;
    for (const auto bit : {MaterialFeatureOverlay, MaterialFeatureBrowOverlay, MaterialFeatureIndependentCoverage,
             MaterialFeatureHairAnisotropy, MaterialFeatureSceneRefraction, MaterialFeatureHairProjectedRamp,
             MaterialFeatureEyeRadialSurface, MaterialFeatureFaceSdfEligible, MaterialFeatureHairPixelIntegral,
             MaterialFeatureMirroredCoarseUv, MaterialFeatureSceneTint, MaterialFeatureMultiplyComposite}) {
        m.materialFeatures = bit;
        if (canShareMsaaLighting(m, 1.F)) throw std::runtime_error("Incompatible feature entered shared lighting");
    }
    for (unsigned bits = 0; bits < 16; ++bits) {
        std::string base = "folder_samples/mesh";
        if (bits & 1) base += "_object";
        if (bits & 2) base += "_bindless";
        const auto primary = sceneFragmentVariant(base + ".frag.spv", true, bits & 4, bits & 8);
        const auto path = sharedLightingFragment(primary);
        if (!isSharedLightingFragment(path) || isSharedLightingFragment(primary) ||
            materialFallbackFragment(path, true, false) != path.substr(0, path.size() - 9) + "_lighting.frag.spv")
            throw std::runtime_error("Shared lighting program family mismatch");
    }
    for (const auto* bad : {"mesh.frag.spv", "folder_samples/mesh.frag.spv", "character_snapshot_samples.frag.spv",
                            "mesh_samples_coverage.frag.spv", "mesh_samples_samples.frag.spv", "mesh_samples.bad"}) {
        try { static_cast<void>(sharedLightingFragment(bad)); }
        catch (const std::invalid_argument&) { continue; }
        throw std::runtime_error("Invalid shader identity accepted");
    }
}
} // namespace

int main(){
    checkSharedMsaaLighting();
    checkSurfaceDemand();
    for (const auto type : {AssetMaterialClass::Hair, AssetMaterialClass::Fabric}) {
        AssetMaterial lit;
        lit.alphaMode = AssetAlphaMode::Blend;
        lit.materialClass = type;
        lit.materialProfileVersion = 2;
        lit.blendDepth.present = lit.blendDepth.write = true;
        lit.materialFeatures = MaterialFeatureStylizedShadow | MaterialFeatureDiffuseRamp;
        lit.materialFeatures |= type == AssetMaterialClass::Hair
            ? MaterialFeatureHairAnisotropy | MaterialFeatureHairProjectedRamp | MaterialFeatureExplicitHairFrame
            : MaterialFeatureNprDiffuse | MaterialFeatureSqrtAlphaShadow;
        if (!earlyDepthWritingBlendMaterial(lit)) return 80;
        lit.blendDepth.compare = AssetMaterial::BlendDepth::Compare::LessOrEqual;
        if (!earlyDepthWritingBlendMaterial(lit)) return 81;
        for (const auto feature : {MaterialFeatureIndependentCoverage, MaterialFeatureMultiplyComposite,
                 MaterialFeatureHairPixelIntegral, MaterialFeatureMirroredCoarseUv, MaterialFeatureSceneRefraction,
                 MaterialFeatureUnlitSurface, MaterialFeatureOverlay, MaterialFeatureSceneTint}) {
            auto unsafe = lit;
            unsafe.materialFeatures |= feature;
            if (earlyDepthWritingBlendMaterial(unsafe)) return 82;
        }
        auto changed = lit;
        changed.blendDepth.write = false;
        if (earlyDepthWritingBlendMaterial(changed)) return 83;
        changed = lit; changed.alphaMode = AssetAlphaMode::Mask;
        if (earlyDepthWritingBlendMaterial(changed)) return 84;
        changed = lit; changed.coverageTexture.present = true;
        if (earlyDepthWritingBlendMaterial(changed)) return 85;
        changed = lit; changed.unlitTextureLayers.present = true;
        if (earlyDepthWritingBlendMaterial(changed)) return 86;
        changed = lit; changed.materialClass = AssetMaterialClass::Eye;
        if (earlyDepthWritingBlendMaterial(changed)) return 87;
        changed = lit; changed.materialProfileVersion = 1;
        if (earlyDepthWritingBlendMaterial(changed)) return 88;
        changed = lit; changed.blendDepth.present = false;
        if (earlyDepthWritingBlendMaterial(changed)) return 89;
    }

    {
        AssetMaterial cloth;
        cloth.materialProfileVersion = 2;
        cloth.materialClass = AssetMaterialClass::Fabric;
        cloth.alphaMode = AssetAlphaMode::Opaque;
        cloth.materialFeatures = MaterialFeatureNprDiffuse;
        cloth.mainLightShadow = MaterialMainLightShadow::ObjectShadow;
        if (!specializedLitSurface(cloth)) return 93;
        if (!reusableFabric(cloth,1.F) || reusableFabric(cloth,.999F)) return 101;
        auto copy = cloth;
        copy.outlineSurface.projectSurface = true;
        if (reusableFabric(copy,1.F)) return 102;
        copy = cloth;
        copy.blendDepth.present = true;
        if (reusableFabric(copy,1.F)) return 103;
        copy = cloth;
        copy.coverageTexture.present = true;
        if (reusableFabric(copy,1.F)) return 104;
        copy = cloth;
        copy.nprDiffuse.screenLightingNormal = true;
        if (reusableFabric(copy,1.F)) return 105;
        copy = cloth;
        copy.materialFeatures |= MaterialFeatureMultiplyComposite;
        if (reusableFabric(copy,1.F)) return 106;
        copy = cloth;
        copy.materialFeatures |= MaterialFeatureSceneTint;
        if (reusableFabric(copy,1.F)) return 107;
        copy = cloth;
        copy.alphaMode = AssetAlphaMode::Mask;
        if (reusableFabric(copy,1.F)) return 108;
        copy = cloth;
        copy.materialFeatures |= MaterialFeatureSceneRefraction;
        if (reusableFabric(copy,1.F)) return 109;
        copy = cloth;
        copy.materialFeatures |= MaterialFeatureR11G11B10Output;
        if (reusableFabric(copy,1.F)) return 110;

        auto altered = cloth;
        altered.alphaMode = AssetAlphaMode::Blend;
        if (specializedLitSurface(altered)) return 94;
        altered = cloth;
        altered.materialProfileVersion = 1;
        if (specializedLitSurface(altered)) return 95;
        altered = cloth;
        altered.environmentLighting.reflectionLayer = 1;
        if (litSurfaceKey(altered) == litSurfaceKey(cloth)) return 96;
        altered = cloth;
        altered.mainLightShadow = MaterialMainLightShadow::Scene;
        if (litSurfaceKey(altered) == litSurfaceKey(cloth) || specializedLitSurface(altered)) return 97;
        AssetMaterial hair;
        hair.materialProfileVersion = 2;
        hair.materialClass = AssetMaterialClass::Hair;
        hair.alphaMode = AssetAlphaMode::Mask;
        hair.materialFeatures = MaterialFeatureHairAnisotropy | MaterialFeatureIndependentCoverage;
        hair.coverageTexture.present = true;
        if (!specializedLitSurface(hair)) return 98;
        hair.coverageTexture.present = false;
        if (specializedLitSurface(hair)) return 99;
        hair.coverageTexture.present = true;
        hair.materialFeatures |= MaterialFeatureMirroredCoarseUv;
        if (specializedLitSurface(hair)) return 100;
    }

    AssetMaterial glass;
    glass.materialClass=AssetMaterialClass::Generic;
    glass.alphaMode=AssetAlphaMode::Blend;
    glass.materialFeatures=MaterialFeatureSceneRefraction;
    if(!earlyRefractionMaterial(glass))return 50;
    glass.materialFeatures|=MaterialFeatureEmissiveMask;
    if(!earlyRefractionMaterial(glass))return 51;
    for(unsigned bit=0;bit<32;++bit){
        const auto feature=1U<<bit;
        if(glass.materialFeatures&feature)continue;
        auto extra=glass;extra.materialFeatures|=feature;
        if(earlyRefractionMaterial(extra))return 52;
    }
    auto other=glass;other.materialFeatures=MaterialFeatureEmissiveMask;
    if(earlyRefractionMaterial(other))return 53;
    other=glass;other.blendDepth.present=true;
    if(earlyRefractionMaterial(other))return 54;
    other=glass;other.alphaMode=AssetAlphaMode::Mask;
    if(earlyRefractionMaterial(other))return 55;
    other=glass;other.colorAdjustment.present=true;
    if(earlyRefractionMaterial(other))return 56;
    auto emissive=glass;
    emissive.materialFeatures=MaterialFeatureNeutralFallback|MaterialFeatureEmissiveMask;
    emissive.doubleSided=true;
    if(!earlyReadOnlyBlendMaterial(emissive)||earlyRefractionMaterial(emissive))return 57;
    const auto refraction = refractionBlendFeatures();
    if (refraction.matches(emissive.materialFeatures) || refraction.matches(0)) return 90;
    for (auto flags : {0U, 0x40000000U, 0x80000000U, 0xc0000000U}) {
        for (auto features : {std::uint32_t(MaterialFeatureSceneRefraction), glass.materialFeatures}) {
            const auto submitted = features | flags;
            if (!refraction.matches(submitted) || ((submitted & ~refraction.fixedMask) | refraction.fixedValue) != submitted) return 91;
        }
    }
    if (refraction.fixedValue != MaterialFeatureSceneRefraction
        || refraction.fixedMask != (0x3fffffffU & ~std::uint32_t{MaterialFeatureEmissiveMask})) return 92;

    for(unsigned bit=0;bit<32;++bit){
        auto changed=emissive;
        changed.materialFeatures^=1U<<bit;
        if(earlyReadOnlyBlendMaterial(changed))return 58;
    }
    other=emissive;other.referenceDepthStencil=AssetMaterial::ReferenceDepthStencil::Respect;
    if(earlyReadOnlyBlendMaterial(other))return 59;
    other=emissive;other.blendDepth.present=true;
    if(earlyReadOnlyBlendMaterial(other))return 60;
    other=emissive;other.coverageTexture.present=true;
    if(earlyReadOnlyBlendMaterial(other))return 61;
    other=emissive;other.doubleSided=false;
    if(earlyReadOnlyBlendMaterial(other))return 62;
    other=emissive;other.colorAdjustment.present=true;
    if(earlyReadOnlyBlendMaterial(other))return 63;
    if(integralMaterialProgram("/resources_integral/shaders/mesh.frag.spv"))return 30;
    if(integralMaterialProgram(R"(D:\resources_integral\shaders\mesh.frag.spv)"))return 31;
    if(!integralMaterialProgram("/shaders/mesh_integral_object_bindless_clipmap_field.frag.spv"))return 32;
    if(!integralMaterialProgram("character_snapshot_integral.frag.spv"))return 33;
    if(integralMaterialProgram("mesh.frag.spv"))return 34;
    AssetMaterial material;
    for(auto mode:{AssetAlphaMode::Opaque,AssetAlphaMode::Mask,AssetAlphaMode::Blend}){
        material.alphaMode=mode;
        for(auto flags:{0U,std::uint32_t(MaterialFeatureGeometryShadow),std::uint32_t(MaterialFeatureSqrtAlphaShadow),
            std::uint32_t(MaterialFeatureGeometryShadow|MaterialFeatureSqrtAlphaShadow)}){
            material.materialFeatures=flags;
            const bool expected=(flags&MaterialFeatureGeometryShadow)||(mode==AssetAlphaMode::Opaque&&!(flags&MaterialFeatureSqrtAlphaShadow));
            if(fullyCoveredShadow(material,1.F)!=expected)return 40;
            if(fullyCoveredPrefill(material,1.F)!=(mode==AssetAlphaMode::Opaque))return 42;
            for(float opacity:{0.F,.5F,1.1F,-.1F,std::numeric_limits<float>::quiet_NaN()})
                if(fullyCoveredShadow(material,opacity)||fullyCoveredPrefill(material,opacity))return 41;
        }
    }
    material={};
    if(extendedMaterialLighting(material))return 23;
    material.environmentLighting.diffuse=MaterialEnvironmentSource::GlobalEnvironment;
    if(!extendedMaterialLighting(material))return 24;
    material.environmentLighting={};
    material.environmentLighting.reflection=MaterialEnvironmentSource::GlobalEnvironment;
    if(!extendedMaterialLighting(material))return 25;
    material.environmentLighting={};
    material.mainLightShadow=MaterialMainLightShadow::ObjectShadow;
    if(!extendedMaterialLighting(material))return 26;
    material.mainLightShadow=MaterialMainLightShadow::Scene;
    material.nprDiffuse.present=true;
    material.nprDiffuse.rampComposition=AssetMaterial::NprDiffuse::RampComposition::ViewRampAlpha;
    if(!extendedMaterialLighting(material))return 28;
    material.nprDiffuse.rampComposition=AssetMaterial::NprDiffuse::RampComposition::ViewFacingMask;
    if(!extendedMaterialLighting(material))return 37;
    material.nprDiffuse.rampComposition=AssetMaterial::NprDiffuse::RampComposition::MaskVisibility;
    if(extendedMaterialLighting(material))return 29;
    material.nprDiffuse.rimResponse=AssetMaterial::NprDiffuse::RimResponse::FaceMasked;
    if(!extendedMaterialLighting(material))return 36;
    material.nprDiffuse.rimResponse=AssetMaterial::NprDiffuse::RimResponse::ScreenDepth;
    material.nprDiffuse.present=false;
    if(sceneFragmentVariant("mesh.frag.spv",true,true,true,true)
        !="mesh_samples_clipmap_field_lighting.frag.spv")return 27;
    if(sceneFragmentVariant("mesh.frag.spv",true,true,true,true,true)
        !="mesh_samples_clipmap_field_lighting_coverage.frag.spv")return 35;
    if(!ordinaryOpaqueMaterial(material))return 1;
    if(!opaqueRadianceMaterial(material,1.F) || opaqueRadianceMaterial(material,.75F))return 61;
    material.coverageTexture.present=true;
    if(opaqueRadianceMaterial(material,1.F))return 62;
    material.coverageTexture.present=false;
    material.environmentLighting.fittedSpecular=true;
    if(opaqueRadianceMaterial(material,1.F))return 63;
    material.environmentLighting.fittedSpecular=false;
    material.materialFeatures=MaterialFeatureEmissiveMask|MaterialFeatureNeutralFallback;
    if(!opaqueRadianceMaterial(material,1.F))return 64;
    material.materialFeatures=0;
    material.colorAdjustment.present=true;
    if(ordinaryOpaqueMaterial(material)||!extendedMaterialLighting(material))return 38;
    material.colorAdjustment.present=false;
    material.materialFeatures=0xffffffffU;
    if(ordinaryOpaqueMaterial(material))return 2;
    material.materialFeatures=0;
    if(!ordinaryOpaqueMaterial(material))return 5;
    material.materialFeatures=MaterialFeatureEmissiveMask;
    if(!ordinaryOpaqueMaterial(material))return 7;
    material.materialFeatures=MaterialFeatureNeutralFallback|MaterialFeatureEmissiveMask;
    if(!ordinaryOpaqueMaterial(material))return 8;
    for(unsigned bit=0;bit<32;++bit){
        material.materialFeatures=MaterialFeatureNeutralFallback|(1U<<bit);
        if(ordinaryOpaqueMaterial(material)!=(bit==3||bit==5))return 6;
    }
    material.materialFeatures=MaterialFeatureNeutralFallback;
    for(auto mode:{AssetAlphaMode::Mask,AssetAlphaMode::Blend}){
        material.alphaMode=mode;if(ordinaryOpaqueMaterial(material))return 3;
    }
    material.alphaMode=AssetAlphaMode::Opaque;
    for(unsigned category=1;category<=10;++category){
        material.materialClass=static_cast<AssetMaterialClass>(category);
        if(ordinaryOpaqueMaterial(material))return 4;
    }
    std::cout<<"Ordinary opaque policy: final class/alpha eligibility passed\n";
    if(sceneFragmentVariant("mesh.frag.spv",false,false)!="mesh.frag.spv")return 10;
    if(sceneFragmentVariant("mesh.frag.spv",true,false)!="mesh_samples.frag.spv")return 11;
    if(sceneFragmentVariant("mesh.frag.spv",false,true)!="mesh_clipmap.frag.spv")return 12;
    if(sceneFragmentVariant("/character_snapshot_object_bindless.frag.spv",true,true)
        !="/character_snapshot_object_bindless_samples_clipmap.frag.spv")return 13;
    bool invalid=false;try{(void)sceneFragmentVariant("mesh.vert.spv",false,true);}catch(const std::invalid_argument&){invalid=true;}
    if(!invalid)return 14;
    if(sceneFragmentVariant("mesh.frag.spv",false,false,true)!="mesh_field.frag.spv")return 15;
    if(sceneFragmentVariant("mesh.frag.spv",true,true,true)!="mesh_samples_clipmap_field.frag.spv")return 16;

    if(surfaceFacingIndex(false,false)!=0||surfaceFacingIndex(false,true)!=1
        ||surfaceFacingIndex(true,false)!=2||surfaceFacingIndex(true,true)!=3)return 17;

    const auto empty=fixedMaterialFeatures(0xffffffffU,0);
    if(empty.fixedMask||empty.fixedValue||!empty.matches(0xffffffffU))return 18;
    const auto shared=fixedMaterialFeatures(32,32);
    if(shared.fixedMask!=0x3fffffffU||shared.fixedValue!=32
        ||!shared.matches(32|0xc0000000U)||shared.matches(0)||shared.matches(33))return 19;
    const auto varied=fixedMaterialFeatures(32,40);
    if(varied.fixedMask!=0x3ffffff7U||varied.fixedValue!=32
        ||!varied.matches(32)||!varied.matches(40|0xc0000000U)
        ||varied.matches(0)||varied.matches(33))return 20;
    const auto viewOwned=fixedMaterialFeatures(32|0xc0000000U,40|0xc0000000U);
    if(viewOwned.fixedMask!=varied.fixedMask||viewOwned.fixedValue!=varied.fixedValue)return 21;
    const auto dynamic=fixedMaterialFeatures(0,0xffffffffU);
    if(dynamic.fixedMask||dynamic.fixedValue||!dynamic.matches(0xffffffffU))return 22;
    std::cout<<"Material feature policy: common bits, varying bits, view ownership and changed-material fallback passed\n";

    // Single-pass main-only opaque policy
    AssetMaterial spOpaque{};
    spOpaque.alphaMode = AssetAlphaMode::Opaque;
    spOpaque.materialClass = AssetMaterialClass::Fabric;
    if (mainOnlyOpaqueMaterial(spOpaque, true)) return 93;
    auto spOverlay = spOpaque; spOverlay.materialClass = AssetMaterialClass::Overlay;
    if (!mainOnlyOpaqueMaterial(spOverlay, true)) return 94;
    auto spScreenNorm = spOpaque; spScreenNorm.nprDiffuse.screenLightingNormal = true;
    if (!mainOnlyOpaqueMaterial(spScreenNorm, true)) return 95;
    auto spMul = spOpaque; spMul.materialFeatures = MaterialFeatureMultiplyComposite;
    if (!mainOnlyOpaqueMaterial(spMul, true)) return 96;
    auto spColorAdj = spOpaque; spColorAdj.colorAdjustment.present = true;
    if (mainOnlyOpaqueMaterial(spColorAdj, true)) return 97; // linear (1,1,1,0) stays single-pass
    spColorAdj.colorAdjustment.brightness = 1.2F;
    if (!mainOnlyOpaqueMaterial(spColorAdj, true) || mainOnlyOpaqueMaterial(spColorAdj, false)) return 98;

    // Early unlit blend policy
    AssetMaterial unlitVfx{};
    unlitVfx.alphaMode = AssetAlphaMode::Blend;
    unlitVfx.materialClass = AssetMaterialClass::Generic;
    unlitVfx.unlitTextureLayers.present = true;
    unlitVfx.materialFeatures = MaterialFeatureUnlitSurface | MaterialFeatureUnlitTextureLayers | MaterialFeatureEmissiveMask;
    if (!earlyUnlitBlendMaterial(unlitVfx)) return 99;
    auto unlitFog = unlitVfx; unlitFog.unlitTextureLayers.fogMode = UnlitTextureLayers::FogMode::Scene;
    if (earlyUnlitBlendMaterial(unlitFog)) return 100;
    auto unlitStencil = unlitVfx; unlitStencil.materialStencil.enabled = true;
    if (earlyUnlitBlendMaterial(unlitStencil)) return 101;

    // Early lit read-only blend policy (e.g. translucent character cloth)
    AssetMaterial litClothBlend{};
    litClothBlend.alphaMode = AssetAlphaMode::Blend;
    litClothBlend.materialClass = AssetMaterialClass::Fabric;
    litClothBlend.environmentLighting.diffuse = MaterialEnvironmentSource::GlobalEnvironment;
    litClothBlend.materialFeatures = MaterialFeatureNprDiffuse | MaterialFeatureEmissiveMask;
    if (!earlyLitReadOnlyBlendMaterial(litClothBlend)) return 102;
    auto litBlendDepth = litClothBlend; litBlendDepth.blendDepth.present = true;
    if (earlyLitReadOnlyBlendMaterial(litBlendDepth)) return 103;
    auto litMul = litClothBlend; litMul.materialFeatures |= MaterialFeatureMultiplyComposite;
    if (earlyLitReadOnlyBlendMaterial(litMul)) return 104;
}
