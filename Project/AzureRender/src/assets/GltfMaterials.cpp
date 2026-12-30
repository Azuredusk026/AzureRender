#include "assets/GltfImportInternal.hpp"
#include "assets/EnvironmentUnlit.hpp"
#include "assets/GltfSceneImageCache.hpp"
#include "assets/MaterialBlendDepth.hpp"
#include "assets/MaterialColorAdjustment.hpp"
#include "assets/MaterialNprDetail.hpp"
#include "assets/MaterialOrigin.hpp"
#include "assets/MaterialOutputPrecision.hpp"
#include "assets/MaterialRefractionFlow.hpp"
#include "assets/MaterialUvPolicy.hpp"
#include "assets/MaterialRimResponse.hpp"
#include "assets/ShadowColorLut.hpp"
#include "assets/StylizedToonMaterial.hpp"
#include "assets/ToonEmissionTrack.hpp"
#include "assets/image/ImageCodec.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <tiny_gltf.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <functional>
#include <iostream>
#include <initializer_list>
#include <limits>
#include <optional>
#include <set>
#include <string_view>
#include <stdexcept>
#include <utility>

namespace {
using azurerender::gltf::AuthoredImageMips;

void loadLightmap(const tinygltf::Material& source, const tinygltf::Model& model,
                  AssetMaterial& material, int& image) {
    if (!source.extras.IsObject() || !source.extras.Has("azureLightmap")) return;
    const auto& raw = source.extras.Get("azureLightmap");
    const auto reject = [&](const std::string& reason) {
        throw std::invalid_argument(material.name + " azureLightmap: " + reason);
    };
    if (image >= 0 || source.occlusionTexture.index >= 0) reject("style mask slot already in use");
    if (!raw.IsObject() || !raw.Has("schemaVersion") || !raw.Get("schemaVersion").IsInt() ||
        raw.Get("schemaVersion").GetNumberAsInt() != 1 || !raw.Has("texture") || !raw.Get("texture").IsInt())
        reject("expected version 1 and a texture index");
    for (const auto& key : raw.Keys())
        if (key != "schemaVersion" && key != "texture" && key != "scaleOffset" && key != "intensity")
            reject("unknown field " + key);
    const auto texture = raw.Get("texture").GetNumberAsInt();
    if (texture < 0 || static_cast<std::size_t>(texture) >= model.textures.size()) reject("invalid texture");
    image = model.textures[texture].source;
    if (image < 0 || static_cast<std::size_t>(image) >= model.images.size()) reject("missing source image");
    auto& map = material.lightmap.emplace();
    if (raw.Has("scaleOffset")) {
        const auto& transform = raw.Get("scaleOffset");
        if (!transform.IsArray() || transform.ArrayLen() != 4) reject("expected scaleOffset[4]");
        for (int i = 0; i < 4; ++i) {
            const auto& value = transform.Get(i);
            if (!value.IsNumber() || !std::isfinite(static_cast<float>(value.GetNumberAsDouble())))
                reject("non-finite scaleOffset");
            map.scaleOffset[i] = static_cast<float>(value.GetNumberAsDouble());
        }
    }
    if (raw.Has("intensity")) {
        const auto& value = raw.Get("intensity");
        if (!value.IsNumber() || !(value.GetNumberAsDouble() >= 0 && value.GetNumberAsDouble() <= 64))
            reject("expected intensity in [0,64]");
        map.intensity = static_cast<float>(value.GetNumberAsDouble());
    }
    auto& settings = material.textureSettings[4];
    settings.usage = settings.colorSpace = "linear";
    settings.wrapU = settings.wrapV = "clamp";
}

void validateLightmapMaterial(const AssetMaterial& material) {
    if (!material.lightmap) return;
    // Static alpha-blended surfaces use the same diffuse irradiance input.
    // Opacity stays in base color and remains independent of the style-mask slot.
    if (material.materialClass != AssetMaterialClass::Generic || material.alphaMode == AssetAlphaMode::Mask ||
        material.styleMaskTexturePresent || material.unlitTextureLayers.present || material.nprDiffuse.present ||
        material.transmission > 0 || material.eyeSurface.present || material.projectedHairRamp.present ||
        (material.materialFeatures & (MaterialFeatureOverlay | MaterialFeatureBrowOverlay | MaterialFeatureDiffuseRamp |
            MaterialFeatureSceneRefraction | MaterialFeatureUnlitSurface | MaterialFeatureMultiplyComposite |
            MaterialFeatureSceneTint | MaterialFeatureDualFaceSdf)))
        throw std::invalid_argument(material.name + " azureLightmap requires an opaque or blended generic surface with a free style mask");
    const auto& settings = material.textureSettings[4];
    if (settings.colorSpace != "linear" || settings.usage != "linear" ||
        settings.wrapU != "clamp" || settings.wrapV != "clamp")
        throw std::invalid_argument(material.name + " azureLightmap requires a linear clamp sampler");
}

std::optional<float> normalXYThreshold(const tinygltf::Material* material, bool hasImage) {
    if (!material) return std::nullopt;
    const auto& info = material->normalTexture;
    if (!info.extras.IsObject() || !info.extras.Has("azureNormalXY")) return std::nullopt;
    const auto& config = info.extras.Get("azureNormalXY");
    if (!hasImage || info.scale != 1.0 || !config.IsObject() || config.Keys().size() != 2
        || !config.Has("schemaVersion") || !config.Get("schemaVersion").IsInt()
        || config.Get("schemaVersion").GetNumberAsInt() != 1 || !config.Has("deadZone")
        || !config.Get("deadZone").IsNumber()) {
        throw std::invalid_argument("normalTexture.extras.azureNormalXY requires an image, unit scale, schemaVersion 1 and deadZone");
    }
    const double threshold = config.Get("deadZone").GetNumberAsDouble();
    if (!(threshold >= 0. && static_cast<float>(threshold) < 1.F)) {
        throw std::invalid_argument("azureNormalXY.deadZone must be in [0, 1)");
    }
    return static_cast<float>(threshold);
}

std::array<float, 4> readMaterialVectorExtra(
    const tinygltf::Value& extras,
    const std::string& key,
    const std::array<float, 4>& fallback);

AssetMaterialClass materialClassFromName(const std::string& value) {
    std::string normalized = value;
    std::transform(
        normalized.begin(),
        normalized.end(),
        normalized.begin(),
        [](const unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    if (normalized == "skin") return AssetMaterialClass::Skin;
    if (normalized == "face") return AssetMaterialClass::Face;
    if (normalized == "hair") return AssetMaterialClass::Hair;
    if (normalized == "fabric") return AssetMaterialClass::Fabric;
    if (normalized == "metal") return AssetMaterialClass::Metal;
    if (normalized == "eye") return AssetMaterialClass::Eye;
    if (normalized == "overlay") return AssetMaterialClass::Overlay;
    if (normalized == "emissive") return AssetMaterialClass::Emissive;
    if (normalized == "showcase") return AssetMaterialClass::Showcase;
    if (normalized == "environment") return AssetMaterialClass::Environment;
    return AssetMaterialClass::Generic;
}

std::uint32_t defaultMaterialFeatures(const AssetMaterialClass value) {
    switch (value) {
        case AssetMaterialClass::Hair:
            return MaterialFeatureStylizedShadow
                | MaterialFeatureHairAnisotropy;
        case AssetMaterialClass::Face:
            return MaterialFeatureStylizedShadow
                | MaterialFeatureFaceSdfEligible;
        case AssetMaterialClass::Overlay:
            return MaterialFeatureOverlay;
        case AssetMaterialClass::Emissive:
            return MaterialFeatureEmissiveMask;
        case AssetMaterialClass::Environment:
            return MaterialFeatureUnlitSurface;
        case AssetMaterialClass::Showcase:
            return 0;
        case AssetMaterialClass::Generic:
            return MaterialFeatureNeutralFallback;
        default:
            return MaterialFeatureStylizedShadow;
    }
}

bool isBrowMaterialName(const std::string& name) {
    std::string normalized = name;
    std::transform(
        normalized.begin(),
        normalized.end(),
        normalized.begin(),
        [](const unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return normalized.find("brow") != std::string::npos;
}

std::array<float, 4> defaultStyleParameters(
    const AssetMaterialClass value) {
    switch (value) {
        case AssetMaterialClass::Skin: return {0.90F, 0.80F, 0.35F, 0.35F};
        case AssetMaterialClass::Face: return {0.85F, 0.75F, 0.15F, 0.25F};
        case AssetMaterialClass::Hair: return {1.00F, 1.00F, 0.40F, 0.65F};
        case AssetMaterialClass::Fabric: return {1.00F, 1.00F, 0.60F, 0.50F};
        case AssetMaterialClass::Metal: return {0.85F, 0.75F, 1.35F, 0.75F};
        case AssetMaterialClass::Eye: return {0.65F, 0.50F, 0.65F, 0.25F};
        case AssetMaterialClass::Overlay: return {0.00F, 0.00F, 0.00F, 0.00F};
        case AssetMaterialClass::Emissive: return {0.50F, 0.00F, 0.00F, 0.00F};
        default: return {1.00F, 1.00F, 1.00F, 1.00F};
    }
}

std::array<float, 4> defaultFeatureParameters(
    const AssetMaterialClass value) {
    switch (value) {
        case AssetMaterialClass::Skin: return {0.75F, 0.00F, 1.00F, 0.00F};
        case AssetMaterialClass::Face: return {0.65F, 0.00F, 1.00F, 1.00F};
        case AssetMaterialClass::Hair: return {0.85F, 1.00F, 1.00F, 0.00F};
        case AssetMaterialClass::Eye: return {0.50F, 0.00F, 1.00F, 0.00F};
        case AssetMaterialClass::Overlay: return {0.00F, 0.00F, 0.00F, 0.00F};
        case AssetMaterialClass::Emissive: return {0.50F, 0.00F, 1.50F, 0.00F};
        default: return {1.00F, 0.00F, 1.00F, 0.00F};
    }
}

AssetMaterialClass inferLegacyMaterialClass(const std::string& name) {
    std::string normalized = name;
    std::transform(
        normalized.begin(),
        normalized.end(),
        normalized.begin(),
        [](const unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    if (normalized.find("hairshadow") != std::string::npos
        || normalized.find("eyeshadow") != std::string::npos
        || normalized.find("brow") != std::string::npos) {
        return AssetMaterialClass::Overlay;
    }
    if (normalized.find("face") != std::string::npos) {
        return AssetMaterialClass::Face;
    }
    if (normalized.find("iris") != std::string::npos
        || normalized.find("eye") != std::string::npos) {
        return AssetMaterialClass::Eye;
    }
    if (normalized.find("hair") != std::string::npos) {
        return AssetMaterialClass::Hair;
    }
    if (normalized.find("body") != std::string::npos
        || normalized.find("skin") != std::string::npos) {
        return AssetMaterialClass::Skin;
    }
    if (normalized.find("cloth") != std::string::npos
        || normalized.find("fabric") != std::string::npos) {
        return AssetMaterialClass::Fabric;
    }
    if (normalized.find("metal") != std::string::npos) {
        return AssetMaterialClass::Metal;
    }
    return AssetMaterialClass::Generic;
}

std::uint32_t materialFeatureFromName(const std::string& value) {
    if (value == "stylized-shadow") return MaterialFeatureStylizedShadow;
    if (value == "hair-anisotropy") return MaterialFeatureHairAnisotropy;
    if (value == "face-sdf-eligible") return MaterialFeatureFaceSdfEligible;
    if (value == "emissive-mask") return MaterialFeatureEmissiveMask;
    if (value == "overlay") return MaterialFeatureOverlay;
    if (value == "neutral-fallback") return MaterialFeatureNeutralFallback;
    if (value == "brow-overlay") return MaterialFeatureBrowOverlay;
    if (value == "surface-ao") return MaterialFeatureSurfaceAo;
    if (value == "scene-tint") return MaterialFeatureSceneTint;
    if (value == "hair-ramp") return MaterialFeatureHairRamp;
    if (value == "scene-refraction") return MaterialFeatureSceneRefraction;
    if (value == "diffuse-ramp") return MaterialFeatureDiffuseRamp;
    if (value == "silhouette-outline") return MaterialFeatureSilhouetteOutline;
    if (value == "multiply-composite") return MaterialFeatureMultiplyComposite;
    if (value == "hair-projected-ramp") return MaterialFeatureHairProjectedRamp;
    if (value == "hair-pixel-integral") return MaterialFeatureHairPixelIntegral;
    if (value == "r11g11b10-output") return MaterialFeatureR11G11B10Output;
    if (value == "mirrored-coarse-uv") return MaterialFeatureMirroredCoarseUv;
    if (value == "eye-radial-surface") return MaterialFeatureEyeRadialSurface;
    if (value == "unlit-surface") return MaterialFeatureUnlitSurface;
    if (value == "unlit-texture-layers") return MaterialFeatureUnlitTextureLayers;
    if (value == "geometry-shadow") return MaterialFeatureGeometryShadow;
    if (value == "sqrt-alpha-shadow") return MaterialFeatureSqrtAlphaShadow;
    return 0;
}

void readNprDetail(const nlohmann::json& profile, AssetMaterial& material, const std::string& context) {
    for (const auto* name : {"angelRing", "softShadow"}) {
        if (!profile.contains(name)) continue;
        const auto& data = profile.at(name);
        const bool hair = std::string_view(name) == "angelRing";
        const std::string prefix = context + ": " + name;
        if (!profile.contains("features") || !data.is_object() || data.size() != 6 || !data.contains("schemaVersion")
            || !data.at("schemaVersion").is_number_integer() || data.at("schemaVersion") != 1
            || !data.contains("color") || !data.at("color").is_array() || data.at("color").size() != 3)
            throw std::invalid_argument(prefix + " requires version one, four parameters and RGB");
        // Class defaults add runtime flags. The opt-in profile must also
        // declare the corresponding feature in the source document.
        const auto& features = profile.at("features");
        const auto* required = hair ? "hair-anisotropy" : "stylized-shadow";
        if (!features.is_array() || std::find(features.begin(), features.end(), required) == features.end())
            throw std::invalid_argument(prefix + " requires explicit " + required);
        const auto number = [&](const nlohmann::json& value, double lo, double hi) {
            if (!value.is_number() || !std::isfinite(value.get<double>()) || value < lo || value > hi)
                throw std::invalid_argument(prefix + " value outside its range");
            return value.get<float>();
        };
        const auto field = [&](const char* key, double lo, double hi) {
            if (!data.contains(key)) throw std::invalid_argument(prefix + " missing " + key);
            return number(data.at(key),lo,hi);
        };
        std::array<float,3> color{};
        for (unsigned i=0; i<3; ++i) color[i] = number(data.at("color")[i],0,hair ? 4 : 1);
        if (hair) {
            material.angelRing = AssetMaterial::AngelRing{field("strength",0,4),field("width",.01,1),
                field("elevation",-1,1),field("anisotropy",0,1),color};
        } else {
            material.softShadow = AssetMaterial::SoftShadow{field("strength",0,1),field("width",.01,1),
                field("threshold",-1,1),field("occlusion",0,1),color};
        }
    }
}

void loadStylizedToon(const nlohmann::json&, AssetMaterial&, const std::string&);

void loadMaterialProfile(
    const tinygltf::Material& material,
    AssetMaterial& result) {
    result.name = material.name.empty() ? "UnnamedMaterial" : material.name;
    if(!material.extras_json_string.empty()) {
        const auto authored=nlohmann::json::parse(material.extras_json_string);
        if(authored.is_object()&&authored.contains("azureRenderMaterial")) {
            const auto& profile=authored.at("azureRenderMaterial");
            const std::string context="azureRenderMaterial "+result.name
                +(profile.is_object()&&profile.contains("composite")?" composite":"")
                +(profile.is_object()&&profile.contains("surface")?" unlit surface":"")
                +(profile.is_object()&&profile.contains("eyeSurface")?" eyeSurface":"");
            if(!profile.is_object()||!profile.contains("schemaVersion")
                ||!profile.at("schemaVersion").is_number_integer()
                ||(profile.at("schemaVersion")!=1&&profile.at("schemaVersion")!=2))
                throw std::invalid_argument(context+": unsupported schemaVersion");
            const std::set<std::string> fields{"schemaVersion","class","features","styleParameters","featureParameters",
                "angelRing","softShadow","stylizedToon","environmentUnlit",
                "faceSdf","hair","diffuseRamp","shadowColorLut","eyeSurface","outlineSurface","specularInput","specularRamp","nprDiffuse","surface","composite","sceneRefraction","radianceScale","displayTransform","colorAdjustment","environmentLighting","mainLightShadow","coverageTexture","blendDepth","referenceNormal","referenceDepthStencil","materialStencil"};
            for(const auto& field:profile.items())if(!fields.count(field.key()))throw std::invalid_argument(context+": unknown field "+field.key());
            if (profile.contains("stylizedToon")) loadStylizedToon(profile, result, context);
            if (profile.contains("environmentUnlit"))
                result.environmentUnlit = std::make_shared<const azurerender::EnvironmentUnlit>(
                    azurerender::EnvironmentUnlit::read(profile, material.alphaMode, context));
            readNprDetail(profile,result,context);
            if (profile.contains("referenceDepthStencil")) {
                const auto& value = profile.at("referenceDepthStencil");
                if (profile.at("schemaVersion") != 2 || !value.is_object() || value.size() != 2
                    || !value.contains("schemaVersion") || !value.at("schemaVersion").is_number_integer()
                    || value.at("schemaVersion") != 1 || !value.contains("role")
                    || (value.at("role") != "protect" && value.at("role") != "respect"))
                    throw std::invalid_argument(context + ": referenceDepthStencil requires schemaVersion one, protect or respect, and profile version two");
                using Stencil = AssetMaterial::ReferenceDepthStencil;
                result.referenceDepthStencil = value.at("role") == "protect" ? Stencil::Protect : Stencil::Respect;
            }
            if(profile.contains("referenceNormal")) {
                const auto& value=profile.at("referenceNormal");
                if (profile.at("schemaVersion") != 2 || !value.is_object() || value.size() != 2
                    || !value.contains("schemaVersion") || !value.at("schemaVersion").is_number_integer()
                    || value.at("schemaVersion") != 1 || !value.contains("encoding")
                    || (value.at("encoding") != "sampled-rg" && value.at("encoding") != "geometry"
                        && value.at("encoding") != "hair-point-mip"))
                    throw std::invalid_argument(context + ": referenceNormal requires schemaVersion one, a supported encoding, and profile version two");
                result.sampledReferenceNormal = value.at("encoding") == "sampled-rg";
                result.geometricReferenceNormal = value.at("encoding") == "geometry";
                result.hairPointMipReferenceNormal = value.at("encoding") == "hair-point-mip";
                if ((result.sampledReferenceNormal || result.hairPointMipReferenceNormal) && material.normalTexture.index < 0)
                    throw std::invalid_argument(context + ": sampled referenceNormal requires a standard normal texture");
            }
            if(profile.contains("blendDepth")) {
                const auto& value=profile.at("blendDepth");
                if(profile.contains("surface"))throw std::invalid_argument(context+": blendDepth conflicts with unlit surface ownership");
                if(profile.at("schemaVersion")!=2||!value.is_object()||!value.contains("schemaVersion")
                    ||!value.at("schemaVersion").is_number_integer()||value.at("schemaVersion")!=1)
                    throw std::invalid_argument(context+": blendDepth requires schemaVersion one and profile version two");
                for(const auto& field:value.items())if(field.key()!="schemaVersion"&&field.key()!="write"&&field.key()!="compare")
                    throw std::invalid_argument(context+": unknown blendDepth field "+field.key());
                if(value.contains("write")&&!value.at("write").is_boolean())throw std::invalid_argument(context+": blendDepth.write requires boolean");
                if(value.contains("compare")&&(!value.at("compare").is_string()
                    ||(value.at("compare")!="less"&&value.at("compare")!="less-or-equal")))
                    throw std::invalid_argument(context+": blendDepth.compare requires less or less-or-equal");
                result.blendDepth.present=true;result.blendDepth.write=value.value("write",false);
                result.blendDepth.compare=value.value("compare",std::string("less"))=="less"
                    ?AssetMaterial::BlendDepth::Compare::Less:AssetMaterial::BlendDepth::Compare::LessOrEqual;
            }
            if (profile.contains("materialStencil")) {
                const auto& value = profile.at("materialStencil");
                if (profile.at("schemaVersion") != 2 || material.alphaMode != "BLEND"
                    || !value.is_object() || !value.contains("schemaVersion")
                    || !value.at("schemaVersion").is_number_integer() || value.at("schemaVersion") != 1
                    || profile.contains("blendDepth") || profile.contains("composite")
                    || profile.contains("sceneRefraction"))
                    throw std::invalid_argument(context + ": materialStencil requires a standalone blend material in profile version two");
                const std::set<std::string> fields = {"schemaVersion","reference","readMask","writeMask","compare",
                    "pass","fail","depthFail","depthCompare","depthWrite","queue"};
                for (const auto& field : value.items())
                    if (!fields.count(field.key())) throw std::invalid_argument(context + ": unknown materialStencil field " + field.key());
                const auto integer = [&](const char* field, unsigned fallback, unsigned max) {
                    if (!value.contains(field)) return fallback;
                    const auto& item = value.at(field);
                    if (!item.is_number_integer() || item < 0 || item > max)
                        throw std::invalid_argument(context + ": invalid materialStencil " + field);
                    return item.get<unsigned>();
                };
                const auto select = [&](const char* field, const char* fallback, const auto& names) {
                    const auto name = value.value(field, std::string(fallback));
                    const auto found = std::find(names.begin(), names.end(), name);
                    if (found == names.end()) throw std::invalid_argument(context + ": invalid materialStencil " + field);
                    return found - names.begin();
                };
                static constexpr std::array comparisons{"never","less","equal","less-or-equal","greater","not-equal","greater-or-equal","always"};
                static constexpr std::array operations{"keep","zero","replace","increment-clamp","decrement-clamp","invert","increment-wrap","decrement-wrap"};
                static constexpr std::array depths{"less","less-or-equal","always"};
                auto& stencil = result.materialStencil;
                stencil.enabled = true;
                stencil.reference = static_cast<std::uint8_t>(integer("reference",0,255));
                stencil.readMask = static_cast<std::uint8_t>(integer("readMask",255,255));
                stencil.writeMask = static_cast<std::uint8_t>(integer("writeMask",255,255));
                stencil.queue = static_cast<std::uint16_t>(integer("queue",3000,5000));
                stencil.compare = static_cast<AssetMaterial::MaterialStencil::Test>(select("compare","always",comparisons));
                stencil.pass = static_cast<AssetMaterial::MaterialStencil::Operation>(select("pass","keep",operations));
                stencil.fail = static_cast<AssetMaterial::MaterialStencil::Operation>(select("fail","keep",operations));
                stencil.depthFail = static_cast<AssetMaterial::MaterialStencil::Operation>(select("depthFail","keep",operations));
                stencil.depthCompare = static_cast<AssetMaterial::MaterialStencil::Depth>(select("depthCompare","less",depths));
                stencil.depthWrite = value.value("depthWrite",false);
            }
            if(profile.contains("colorAdjustment")) {
                const auto& value=profile.at("colorAdjustment");
                if(profile.at("schemaVersion")!=2||!value.is_object()||!value.contains("schemaVersion")
                    ||!value.at("schemaVersion").is_number_integer()||value.at("schemaVersion")!=1)
                    throw std::invalid_argument(context+": colorAdjustment requires schemaVersion one and profile version two");
                for(const auto& field:value.items())if(field.key()!="schemaVersion"&&field.key()!="brightness"
                    &&field.key()!="contrast"&&field.key()!="saturation"&&field.key()!="tint"&&field.key()!="rim")
                    throw std::invalid_argument(context+": unknown colorAdjustment field "+field.key());
                const auto number=[&](const nlohmann::json& entry,const char* name,double limit,bool exclusive=false) {
                    if(!entry.is_number())throw std::invalid_argument(context+": invalid colorAdjustment."+name);
                    const double v=entry.get<double>();
                    if(!std::isfinite(v)||v<0.0||v>limit||(exclusive&&v==limit))
                        throw std::invalid_argument(context+": invalid colorAdjustment."+name);
                    return static_cast<float>(v);
                };
                const auto readColor=[&](const auto& entry,auto& color,const char* name) {
                    if(!entry.is_array()||entry.size()!=color.size())
                        throw std::invalid_argument(context+": invalid colorAdjustment."+name);
                    for(std::size_t i=0;i<color.size();++i)color[i]=number(entry.at(i),name,i==3?1.0:16.0);
                };
                auto& adjustment=result.colorAdjustment;
                adjustment.present=true;
                if(value.contains("brightness"))adjustment.brightness=number(value.at("brightness"),"brightness",16.0);
                if(value.contains("contrast"))adjustment.contrast=number(value.at("contrast"),"contrast",16.0);
                if(value.contains("saturation"))adjustment.saturation=number(value.at("saturation"),"saturation",16.0);
                if(value.contains("tint"))readColor(value.at("tint"),adjustment.tint,"tint");
                if(value.contains("rim")) {
                    const auto& rim=value.at("rim");
                    if(!rim.is_object()||rim.size()!=3||!rim.contains("color")||!rim.contains("intensity")||!rim.contains("width"))
                        throw std::invalid_argument(context+": colorAdjustment.rim requires color, intensity and width");
                    readColor(rim.at("color"),adjustment.rimColor,"rim.color");
                    adjustment.rimIntensity=number(rim.at("intensity"),"rim.intensity",16.0);
                    adjustment.rimWidth=number(rim.at("width"),"rim.width",1.0,true);
                }
            }
            if(profile.contains("environmentLighting")) {
                const auto& value=profile.at("environmentLighting");
                if(profile.at("schemaVersion")!=2||!value.is_object()||!value.contains("schemaVersion")
                    ||!value.at("schemaVersion").is_number_integer()||value.at("schemaVersion")!=1)
                    throw std::invalid_argument(context+": environmentLighting requires schemaVersion one and profile version two");
                for(const auto& field:value.items())if(field.key()!="schemaVersion"&&field.key()!="diffuse"
                    &&field.key()!="reflection"&&field.key()!="globalIntensity"&&field.key()!="specularModel"&&field.key()!="reflectionLayer")
                    throw std::invalid_argument(context+": unknown environmentLighting field "+field.key());
                const auto source=[&](const char* key) {
                    if(!value.contains(key))return azurerender::MaterialEnvironmentSource::Scene;
                    const auto& selected=value.at(key);
                    if(!selected.is_string()||(selected!="scene"&&selected!="global-environment"))
                        throw std::invalid_argument(context+": environmentLighting sources require scene or global-environment");
                    return selected=="scene"?azurerender::MaterialEnvironmentSource::Scene
                        :azurerender::MaterialEnvironmentSource::GlobalEnvironment;
                };
                result.environmentLighting.diffuse=source("diffuse");
                result.environmentLighting.reflection=source("reflection");
                if(value.contains("reflectionLayer")) {
                    const auto& layer=value.at("reflectionLayer");
                    if(!layer.is_number_integer()||layer<0||layer>255)
                        throw std::invalid_argument(context+": invalid environmentLighting.reflectionLayer");
                    result.environmentLighting.reflectionLayer=layer.get<unsigned>();
                }
                if(value.contains("specularModel")) {
                    const auto& model=value.at("specularModel");
                    if(!model.is_string()||(model!="scene"&&model!="ggx-multiscatter-fit"))
                        throw std::invalid_argument(context+": invalid environmentLighting.specularModel");
                    result.environmentLighting.fittedSpecular=model=="ggx-multiscatter-fit";
                }
                if(value.contains("globalIntensity")) {
                    const auto& intensity=value.at("globalIntensity");
                    if(!intensity.is_number()||!std::isfinite(intensity.get<double>())
                        ||intensity.get<double>()<0||intensity.get<double>()>16)
                        throw std::invalid_argument(context+": environmentLighting globalIntensity requires zero through sixteen");
                    result.environmentLighting.globalIntensity=static_cast<float>(intensity.get<double>());
                }
            }
            if(profile.contains("mainLightShadow")) {
                const auto& value=profile.at("mainLightShadow");
                if(profile.at("schemaVersion")!=2||!value.is_string()||(value!="scene"&&value!="object-shadow"))
                    throw std::invalid_argument(context+": mainLightShadow requires scene or object-shadow and profile version two");
                result.mainLightShadow=value=="scene"?azurerender::MaterialMainLightShadow::Scene
                    :azurerender::MaterialMainLightShadow::ObjectShadow;
            }
            if(profile.contains("displayTransform")) {
                const auto& value=profile.at("displayTransform");
                if(profile.at("schemaVersion")!=2||!value.is_string()
                    ||(value!="scene"&&value!="linear"))
                    throw std::invalid_argument(context+": displayTransform requires scene or linear and profile version two");
                result.displayTransform=value=="linear"?azurerender::MaterialDisplayTransform::Linear:azurerender::MaterialDisplayTransform::Scene;
            }
            if(profile.contains("radianceScale")) {
                const auto& value=profile.at("radianceScale");
                if(profile.at("schemaVersion")!=2||!value.is_number())
                    throw std::invalid_argument(context+": radianceScale requires a number and profile version two");
                const double authoredScale=value.get<double>();
                if(!std::isfinite(authoredScale)||authoredScale<0||authoredScale>16)
                    throw std::invalid_argument(context+": radianceScale requires a finite number within zero and sixteen");
                result.radianceScale=static_cast<float>(authoredScale);
                azurerender::validateMaterialRadianceScale(result.radianceScale);
            }
            for(const char* key:{"styleParameters","featureParameters"})if(profile.contains(key)) {
                const auto& vector=profile.at(key);
                if(!vector.is_array()||vector.size()!=4)throw std::invalid_argument(context+": invalid "+key);
                for(const auto& value:vector)if(!value.is_number()||!std::isfinite(value.get<double>()))
                    throw std::invalid_argument(context+": invalid "+key);
            }
            if(profile.contains("features")) {
                const auto& features=profile.at("features");std::set<std::string> unique;
                if(!features.is_array())throw std::invalid_argument(context+": features require a string array");
                for(const auto& feature:features)if(!feature.is_string()||!unique.insert(feature.get<std::string>()).second)
                    throw std::invalid_argument(context+": features require unique strings");
            }
        }
    }
    if(material.extras.IsObject()&&material.extras.Has("azureSlotId")){
        const auto& identity=material.extras.Get("azureSlotId");
        if(!identity.IsString()||identity.Get<std::string>().empty())throw std::invalid_argument("azureSlotId requires a nonempty string");
        result.slotId=identity.Get<std::string>();
    }
    result.materialClass = inferLegacyMaterialClass(result.name);
    result.materialFeatures = defaultMaterialFeatures(result.materialClass);
    if (isBrowMaterialName(result.name)) {
        result.materialFeatures |= MaterialFeatureBrowOverlay;
        // Brow-only card expansion in metres and Face-D reconstruction radius.
        result.styleParameters = {0.0012F, 0.0F, 0.0F, 0.0F};
        // Unreal centimetres converted to glTF metres, then opacity,
        // fade distance and base power.
        result.featureParameters = {0.02F, 0.95F, 0.02F, 1.0F};
    }
    if (!material.extras.IsObject()
        || !material.extras.Has("azureRenderMaterial")) {
        return;
    }
    const tinygltf::Value& profile =
        material.extras.Get("azureRenderMaterial");
    if (!profile.IsObject()) {
        throw std::runtime_error(
            "azureRenderMaterial must be an object for " + result.name);
    }
    if (!profile.Has("schemaVersion")
        || !profile.Get("schemaVersion").IsNumber()
        || static_cast<int>(
            profile.Get("schemaVersion").GetNumberAsDouble()) < 1 || static_cast<int>(profile.Get("schemaVersion").GetNumberAsDouble()) > 2) {
        throw std::runtime_error(
            "Unsupported azureRenderMaterial schemaVersion for "
            + result.name);
    }
    if (!profile.Has("class") || !profile.Get("class").IsString()) {
        throw std::runtime_error(
            "azureRenderMaterial.class is required for " + result.name);
    }
    result.materialProfileVersion = static_cast<std::uint32_t>(profile.Get("schemaVersion").GetNumberAsDouble());
    result.materialProfileExplicit = true;
    const std::string className = profile.Get("class").Get<std::string>();
    result.materialClass = materialClassFromName(className);
    if (result.materialClass == AssetMaterialClass::Environment && !result.environmentUnlit)
        throw std::invalid_argument("environment requires environmentUnlit for " + result.name);
    std::string normalizedClassName = className;
    std::transform(
        normalizedClassName.begin(),
        normalizedClassName.end(),
        normalizedClassName.begin(),
        [](const unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    if (result.materialClass == AssetMaterialClass::Generic
        && normalizedClassName != "generic") {
        throw std::runtime_error(
            "Unknown azureRenderMaterial class '" + className
            + "' for " + result.name);
    }
    result.materialFeatures = result.stylizedToon ? 0U : defaultMaterialFeatures(result.materialClass);
    result.styleParameters = defaultStyleParameters(result.materialClass);
    result.featureParameters = defaultFeatureParameters(result.materialClass);
    result.styleParameters = readMaterialVectorExtra(
        profile, "styleParameters", result.styleParameters);
    result.featureParameters = readMaterialVectorExtra(
        profile, "featureParameters", result.featureParameters);
    if (profile.Has("features")) {
        const tinygltf::Value& features = profile.Get("features");
        if (!features.IsArray()) {
            throw std::runtime_error(
                "azureRenderMaterial.features must be an array for "
                + result.name);
        }
        result.materialFeatures = 0;
        for (std::size_t index = 0; index < features.ArrayLen(); ++index) {
            const tinygltf::Value& feature = features.Get(index);
            if (!feature.IsString()) {
                throw std::runtime_error(
                    "azureRenderMaterial feature must be a string for "
                    + result.name);
            }
            const std::string featureName = feature.Get<std::string>();
            const std::uint32_t flag = materialFeatureFromName(featureName);
            if (flag == 0) {
                throw std::runtime_error(
                    "Unknown azureRenderMaterial feature '" + featureName
                    + "' for " + result.name);
            }
            result.materialFeatures |= flag;
        }
    }
    if (result.stylizedToon && result.outlineSurface.present)
        result.materialFeatures |= MaterialFeatureSilhouetteOutline;
    azurerender::validateMaterialOutputPrecision(result);
    azurerender::validateMaterialUvPolicy(result);
    if(result.materialFeatures&MaterialFeatureHairPixelIntegral){
        constexpr auto required=MaterialFeatureHairAnisotropy|MaterialFeatureHairProjectedRamp;
        if(result.materialProfileVersion!=2||result.materialClass!=AssetMaterialClass::Hair
            ||(result.materialFeatures&required)!=required)
            throw std::runtime_error("hair-pixel-integral requires schema 2 projected hair for "+result.name);
    }
    const auto coverage=result.materialFeatures&MaterialFeatureShadowCoverageMask;
    if(coverage&&(result.materialProfileVersion!=2||coverage==MaterialFeatureShadowCoverageMask||result.materialClass==AssetMaterialClass::Showcase))
        throw std::runtime_error("Shadow coverage requires schema 2, a regular surface and one explicit mode for "+result.name);
    if ((result.materialFeatures & MaterialFeatureBrowOverlay) && result.materialProfileVersion == 1) {
        result.featureParameters[0] = std::min(result.featureParameters[0], 0.02F);
        result.styleParameters[0] = std::min(result.styleParameters[0], 0.0012F);
    }
}

std::vector<std::uint8_t> decodeImageRgba(
    const tinygltf::Model& model,
    const int imageIndex,
    const std::array<double, 4>& factor,
    std::uint32_t& width,
    std::uint32_t& height,bool encodedColor=true,const AuthoredImageMips* authored=nullptr,unsigned* levelCount=nullptr,bool normalUsage=false) {
    const auto& image = model.images.at(static_cast<std::size_t>(imageIndex));
    if (image.width <= 0 || image.height <= 0 || image.image.empty()) {
        throw std::runtime_error("glTF material image did not decode");
    }
    width = static_cast<std::uint32_t>(image.width);
    height = static_cast<std::uint32_t>(image.height);
    azurerender::DecodedImage typed;typed.width=width;typed.height=height;typed.sourceChannels=4;
    const auto count=static_cast<std::size_t>(width)*height*4;
    if(image.component!=4)throw std::runtime_error("Material decoder requires RGBA image data");
    if(image.bits==8)typed.rgba8=image.image;
    else if(image.bits==16) {
        if(image.image.size()!=count*2)throw std::runtime_error("Invalid sixteen-bit image storage");
        typed.precision=azurerender::ImagePrecision::UInt16;typed.rgba16.resize(count);std::memcpy(typed.rgba16.data(),image.image.data(),count*2);
    } else if(image.bits==32) {
        if(image.image.size()!=count*4)throw std::runtime_error("Invalid float image storage");
        typed.precision=azurerender::ImagePrecision::Float32;typed.colorSpace=azurerender::ImageColorSpace::Linear;
        typed.rgba32.resize(count);std::memcpy(typed.rgba32.data(),image.image.data(),count*4);
    } else throw std::runtime_error("Unsupported image precision");
    auto converted=azurerender::convertImageToRgba8(std::move(typed),encodedColor);
    auto pixels=std::move(converted.pixels);
    std::array<double,4> factors{};
    for(std::size_t channel=0;channel<4;++channel)factors[channel]=std::clamp(factor[channel],0.0,1.0);
    const bool identity=std::all_of(factors.begin(),factors.end(),[](double value){return value==1.0;});
    if(!identity)for(std::size_t index=0;index<pixels.size();++index)
        pixels[index]=static_cast<std::uint8_t>(static_cast<double>(pixels[index])*factors[index%4]);
    if(authored){const auto found=authored->find(imageIndex);if(found!=authored->end()){
        if(levelCount)*levelCount=static_cast<unsigned>(found->second.levels.size());
        for(std::size_t level=1;level<found->second.levels.size();++level){
            const auto& samples=found->second.levels[level].rgba8;
            if(identity)pixels.insert(pixels.end(),samples.begin(),samples.end());
            else for(std::size_t i=0;i<samples.size();++i)pixels.push_back(static_cast<std::uint8_t>(samples[i]*factors[i%4]));
        }
        if(normalUsage&&found->second.compression=="bc5")azurerender::reconstructBc5NormalPixels(pixels);
    }}
    return pixels;
}

std::array<float, 4> readMaterialColorExtra(
    const tinygltf::Value& extras,
    const std::string& key) {
    std::array<float, 4> result{1.0F, 1.0F, 1.0F, 0.0F};
    if (!extras.IsObject() || !extras.Has(key)) {
        return result;
    }
    const tinygltf::Value& value = extras.Get(key);
    if (!value.IsArray() || value.ArrayLen() < 3) {
        return result;
    }
    for (std::size_t channel = 0; channel < 3; ++channel) {
        const tinygltf::Value& component = value.Get(channel);
        if (!component.IsNumber()) {
            return {1.0F, 1.0F, 1.0F, 0.0F};
        }
        result[channel] = static_cast<float>(
            std::clamp(component.GetNumberAsDouble(), 0.0, 1.0));
    }
    result[3] = 1.0F;
    return result;
}

std::array<float, 4> readMaterialVectorExtra(
    const tinygltf::Value& extras,
    const std::string& key,
    const std::array<float, 4>& fallback) {
    if (!extras.IsObject() || !extras.Has(key)) {
        return fallback;
    }
    const tinygltf::Value& value = extras.Get(key);
    if (!value.IsArray() || value.ArrayLen() < 4) {
        return fallback;
    }
    std::array<float, 4> result{};
    for (std::size_t channel = 0; channel < 4; ++channel) {
        const tinygltf::Value& component = value.Get(channel);
        if (!component.IsNumber()) {
            return fallback;
        }
        result[channel] =
            static_cast<float>(component.GetNumberAsDouble());
    }
    return result;
}

#include "UnlitTextureSurfaceLoader.inc"

void loadUnlitSurface(const tinygltf::Material& material,const tinygltf::Model& model,
    AssetMaterial& result,int& baseImage,int& secondImage,int& coverageImage,int& distortionImage) {
    if(!material.extras.IsObject()||!material.extras.Has("azureRenderMaterial"))return;
    const auto& profile=material.extras.Get("azureRenderMaterial");
    const bool enabled=(result.materialFeatures&MaterialFeatureUnlitSurface)!=0;
    if (result.environmentUnlit) {
        constexpr auto supported = MaterialFeatureUnlitSurface | MaterialFeatureEmissiveMask;
        if (!enabled || (result.materialFeatures & ~supported) || result.transmission != 0 || result.thickness != 0)
            throw std::invalid_argument("environmentUnlit requires an ordinary base and optional emission");
        return;
    }
    // Authored JSON retains null and unknown fields that TinyGLTF omits.
    nlohmann::json authored;
    if(!material.extras_json_string.empty())authored=nlohmann::json::parse(material.extras_json_string);
    const bool authoredSurface=authored.is_object()&&authored.contains("azureRenderMaterial")
        &&authored["azureRenderMaterial"].is_object()&&authored["azureRenderMaterial"].contains("surface");
    const bool layered=(result.materialFeatures&MaterialFeatureUnlitTextureLayers)!=0;
    if(!enabled&&!layered&&!profile.Has("surface")&&!authoredSurface)return;
    if(layered) {
        if(!authoredSurface)throw std::invalid_argument("unlit texture layers require an authored surface");
        loadUnlitTextureSurface(material,model,authored.at("azureRenderMaterial"),result,baseImage,secondImage,coverageImage,distortionImage);
        return;
    }
    if(authored.is_object()&&authored.contains("azureRenderMaterial")) {
        const auto& raw=authored["azureRenderMaterial"];
        if(!raw.contains("features")||!raw["features"].is_array())
            throw std::invalid_argument("unlit surface requires explicit features");
        std::vector<std::string> names;
        for(const auto& value:raw["features"]) {
            if(!value.is_string()||value.get<std::string>().empty())
                throw std::invalid_argument("Invalid unlit surface feature");
            const auto name=value.get<std::string>();
            if(std::find(names.begin(),names.end(),name)!=names.end())
                throw std::invalid_argument("Duplicate unlit surface feature");
            names.push_back(name);
        }
    }
    constexpr std::uint32_t allowed=MaterialFeatureUnlitSurface|MaterialFeatureEmissiveMask|MaterialFeatureShadowCoverageMask;
    if(!enabled||!profile.Has("surface")||profile.Get("schemaVersion").GetNumberAsDouble()!=2
        ||(result.materialClass!=AssetMaterialClass::Generic&&result.materialClass!=AssetMaterialClass::Emissive)
        ||(result.materialFeatures&~allowed)||result.transmission!=0||result.thickness!=0)
        throw std::invalid_argument("unlit surface requires schema 2, generic or emissive class and compatible features");
    const auto& surface=profile.Get("surface");
    if(!surface.IsObject()||!surface.Has("schemaVersion")||!surface.Get("schemaVersion").IsNumber()
        ||surface.Get("schemaVersion").GetNumberAsDouble()!=1||!surface.Has("lighting")
        ||!surface.Get("lighting").IsString()||surface.Get("lighting").Get<std::string>()!="unlit")
        throw std::invalid_argument("Invalid unlit surface schemaVersion or lighting");
    for(const auto& field:surface.Get<tinygltf::Value::Object>())
        if(field.first!="schemaVersion"&&field.first!="lighting")
            throw std::invalid_argument("Unknown unlit surface field: "+field.first);
    if(authoredSurface)for(const auto& field:authored["azureRenderMaterial"]["surface"].items())
        if((field.key()!="schemaVersion"&&field.key()!="lighting")||field.value().is_null())
            throw std::invalid_argument("Invalid unlit surface field: "+field.key());
}

void loadMaterialComposite(const tinygltf::Material& material, AssetMaterial& result) {
    if(!material.extras.IsObject() || !material.extras.Has("azureRenderMaterial"))return;
    const auto& profile=material.extras.Get("azureRenderMaterial");
    const bool enabled=(result.materialFeatures&MaterialFeatureMultiplyComposite)!=0;
    if(!enabled&&!profile.Has("composite"))return;
    constexpr std::uint32_t allowed=MaterialFeatureMultiplyComposite
        |MaterialFeatureOverlay|MaterialFeatureNeutralFallback|MaterialFeatureShadowCoverageMask;
    if(!enabled||!profile.Has("composite")
        ||profile.Get("schemaVersion").GetNumberAsDouble()!=2
        ||(result.materialClass!=AssetMaterialClass::Generic&&result.materialClass!=AssetMaterialClass::Overlay)
        ||result.alphaMode!=AssetAlphaMode::Blend||(result.materialFeatures&~allowed))
        throw std::invalid_argument("multiply composite requires schema 2, generic or overlay class, BLEND and compatible features");
    const auto& composite=profile.Get("composite");
    if(!composite.IsObject()||!composite.Has("schemaVersion")
        ||!composite.Get("schemaVersion").IsNumber()
        ||composite.Get("schemaVersion").GetNumberAsDouble()!=1
        ||!composite.Has("mode")||!composite.Get("mode").IsString()
        ||composite.Get("mode").Get<std::string>()!="multiply")
        throw std::invalid_argument("Invalid composite schemaVersion or mode");
    const auto authored=nlohmann::json::parse(material.extras_json_string);
    const auto& raw=authored.at("azureRenderMaterial").at("composite");
    if(raw.contains("receiver")) {
        const auto& receiver=raw.at("receiver");
        if(!receiver.is_string()||(receiver!="eye"&&receiver!="face"))
            throw std::invalid_argument("Invalid multiply composite receiver");
        result.multiplyReceiver=receiver=="eye"?AssetMaterial::MultiplyReceiver::Eye:AssetMaterial::MultiplyReceiver::Face;
    }
    if(raw.contains("coverageScale")) {
        const auto& scale=raw.at("coverageScale");
        const double value=scale.is_number()?scale.get<double>():-1.;
        if(!std::isfinite(value)||value<0.||value>1.)
            throw std::invalid_argument("Invalid multiply composite coverageScale");
        result.multiplyCoverageScale=static_cast<float>(value);
    }
    if(raw.contains("depthPrepass")) {
        const auto& prepass=raw.at("depthPrepass");
        if(!prepass.is_boolean()||(prepass.get<bool>()
            &&(result.multiplyReceiver==AssetMaterial::MultiplyReceiver::Unrestricted||result.blendDepth.present)))
            throw std::invalid_argument("Invalid multiply composite depthPrepass");
        result.multiplyDepthPrepass=prepass.get<bool>();
    }
    for(const auto& field:raw.items())
        if(field.key()!="schemaVersion"&&field.key()!="mode"&&field.key()!="receiver"&&field.key()!="coverageScale"
            &&field.key()!="depthPrepass")
            throw std::invalid_argument("Unknown composite field: "+field.key());
}

int loadSceneRefraction(const tinygltf::Material& material,
    const tinygltf::Model& model, AssetMaterial& result,int& flowImage) {
    if(!material.extras.IsObject() || !material.extras.Has("azureRenderMaterial"))return -1;
    const auto& profile=material.extras.Get("azureRenderMaterial");
    const bool enabled=(result.materialFeatures&MaterialFeatureSceneRefraction)!=0;
    if(!enabled && !profile.Has("sceneRefraction"))return -1;
    if(!enabled || !profile.Has("sceneRefraction") || result.materialProfileVersion!=2
        || result.materialClass!=AssetMaterialClass::Generic || result.alphaMode!=AssetAlphaMode::Blend
        || (result.materialFeatures&~(MaterialFeatureSceneRefraction|MaterialFeatureSurfaceAo|MaterialFeatureEmissiveMask|MaterialFeatureShadowCoverageMask)))
        throw std::invalid_argument("sceneRefraction requires generic schema 2, transparent queue and compatible features");
    const auto& glass=profile.Get("sceneRefraction");
    if(!glass.IsObject())throw std::invalid_argument("sceneRefraction must be an object");
    const auto scalar=[&](const char* name,float fallback,float maximum) {
        if(!glass.Has(name))return fallback;
        const auto& v=glass.Get(name);
        if(!v.IsNumber())throw std::invalid_argument("Invalid sceneRefraction numeric field");
        const double number=v.GetNumberAsDouble();
        if(!std::isfinite(number)||number<0||number>maximum)throw std::invalid_argument("sceneRefraction field outside range");
        return static_cast<float>(number);
    };
    const auto vector=[&](const char* name,std::array<float,4> fallback) {
        if(!glass.Has(name))return fallback;
        const auto& v=glass.Get(name);
        if(!v.IsArray()||v.ArrayLen()!=4)throw std::invalid_argument("sceneRefraction vector requires four numbers");
        for(unsigned i=0;i<4;++i) {
            const auto& c=v.Get(static_cast<int>(i));
            if(!c.IsNumber()||!std::isfinite(c.GetNumberAsDouble())||std::abs(c.GetNumberAsDouble())>65536)
                throw std::invalid_argument("Invalid sceneRefraction vector component");
            fallback[i]=static_cast<float>(c.GetNumberAsDouble());
        }
        return fallback;
    };
    // Material constants form a per-feature union. Public authoring uses the
    // named object; glass reserves these slots instead of character styling.
    result.styleParameters=vector("uvTransform",{1,1,0,0});
    result.matcapColor=vector("tint",{1,1,1,1});
    // Generic refraction excludes stylized shadow tint. Its spare alpha
    // stores the fraction of environment reflection retained in transmission.
    result.lamShadowColor[3]=scalar("environmentRetention",0,1);
    for(float c:result.matcapColor)if(c<0)throw std::invalid_argument("Refraction tint must be nonnegative");
    result.hairParameters={scalar("contribution",.8F,1),scalar("brightness",1,64),scalar("distortionStrength",0,1),0};
    result.featureParameters={0,0,0,0};
    const auto distortionImage=[&](const tinygltf::Value& entry) {
        if(!entry.Has("texture"))throw std::invalid_argument("sceneRefraction requires a distortion texture");
        const auto& texture=entry.Get("texture");
        const double index=texture.IsNumber()?texture.GetNumberAsDouble():-1;
        if(!std::isfinite(index)||index<0||std::floor(index)!=index||index>=model.textures.size())
            throw std::invalid_argument("Invalid sceneRefraction texture index");
        const int image=model.textures[static_cast<std::size_t>(index)].source;
        if(image<0||static_cast<std::size_t>(image)>=model.images.size())
            throw std::invalid_argument("sceneRefraction distortion image is missing");
        return image;
    };
    const int image=distortionImage(glass);
    if(glass.Has("flow")) {
        const auto& flow=glass.Get("flow");
        if(!flow.IsObject()||flow.Keys().size()!=(flow.Has("oscillation")?5U:4U)||!flow.Has("secondaryStrength"))
            throw std::invalid_argument("sceneRefraction.flow requires two velocities, a texture and a strength");
        if(flow.Has("oscillation")) {
            const auto& wave=flow.Get("oscillation");
            if(!wave.IsArray()||wave.ArrayLen()!=3)
                throw std::invalid_argument("sceneRefraction.flow.oscillation requires UV amplitude and angular speed");
            const auto read=[&](int axis) {
                const auto& part=wave.Get(axis);
                if(!part.IsNumber()||!std::isfinite(part.GetNumberAsDouble())||std::abs(part.GetNumberAsDouble())>1024.)
                    throw std::invalid_argument("Invalid sceneRefraction.flow.oscillation component");
                return static_cast<float>(part.GetNumberAsDouble());
            };
            azurerender::RefractionOscillation{read(0),read(1),read(2)}.store(result);
        }
        const auto velocity=[&](const char* key,int start) {
            if(!flow.Has(key))throw std::invalid_argument("Missing sceneRefraction flow velocity");
            const auto& value=flow.Get(key);
            if(!value.IsArray()||value.ArrayLen()!=2)
                throw std::invalid_argument("sceneRefraction flow velocity requires two components");
            for(int axis=0;axis<2;++axis) {
                const auto& component=value.Get(axis);
                const double speed=component.IsNumber()?component.GetNumberAsDouble():std::numeric_limits<double>::infinity();
                if(!std::isfinite(speed)||std::abs(speed)>64)
                    throw std::invalid_argument("sceneRefraction flow velocity is invalid");
                result.featureParameters[start+axis]=static_cast<float>(speed);
            }
        };
        velocity("primaryVelocity",0);
        velocity("secondaryVelocity",2);
        const auto& value=flow.Get("secondaryStrength");
        const double strength=value.IsNumber()?value.GetNumberAsDouble():-1;
        if(!std::isfinite(strength)||strength<0||strength>1)
            throw std::invalid_argument("sceneRefraction flow strength is invalid");
        flowImage=distortionImage(flow);
        result.textureSettings[6].usage="linear";
        // Zero keeps the static packed-normal interpretation. Flow encodes 1 + the secondary scale.
        result.hairParameters[3]=1.F+static_cast<float>(strength);
    }
    return image;
}

AssetMaterial::CharacterVisibility parseCharacterVisibility(const nlohmann::json& value,const char* field) {
    using Source=AssetMaterial::CharacterVisibility;
    if(value.is_string()) {
        if(value=="one")return Source::One;
        if(value=="scene-visibility")return Source::SceneVisibility;
        if(value=="main-light-shadow")return Source::MainLightShadow;
        if(value=="object-shadow")return Source::ObjectShadow;
    }
    throw std::invalid_argument(std::string("Invalid ")+field);
}

int loadProjectedHairRamp(const tinygltf::Material& material,const tinygltf::Model& model,
    AssetMaterial& result,int& rampImage) {
    if(!material.extras.IsObject()||!material.extras.Has("azureRenderMaterial"))return -1;
    const auto& profile=material.extras.Get("azureRenderMaterial");
    const bool enabled=(result.materialFeatures&MaterialFeatureHairProjectedRamp)!=0;
    const bool declared=profile.IsObject()&&profile.Has("hair")&&profile.Get("hair").IsObject()
        &&profile.Get("hair").Has("projectedRamp");
    if(!enabled&&!declared)return -1;
    constexpr auto conflicts=MaterialFeatureHairRamp|MaterialFeatureFaceSdfEligible|MaterialFeatureDualFaceSdf
        |MaterialFeatureSceneTint|MaterialFeatureSceneRefraction|MaterialFeatureMultiplyComposite
        |MaterialFeatureOverlay|MaterialFeatureBrowOverlay;
    if(!enabled||!declared||profile.Get("schemaVersion").GetNumberAsDouble()!=2||result.materialClass!=AssetMaterialClass::Hair
        ||!(result.materialFeatures&MaterialFeatureHairAnisotropy)||(result.materialFeatures&conflicts)
        ||profile.Has("faceSdf")||profile.Get("hair").Has("rampTexture")
        ||!profile.Get("hair").Has("dataTexture"))
        throw std::invalid_argument("projectedRamp requires schema 2 hair, packed normals and exclusive texture slots");
    const auto& source=profile.Get("hair").Get("projectedRamp");
    if(!source.IsObject()||!source.Has("schemaVersion")||!source.Get("schemaVersion").IsNumber()
        ||source.Get("schemaVersion").GetNumberAsDouble()!=1)
        throw std::invalid_argument("Unsupported projectedRamp schemaVersion");
    const std::vector<std::string> fields={"schemaVersion","parameterTexture","rampTexture","primaryShift",
        "secondaryShift","intensity","secondaryRange","edgeFade","specularNormalScale","surfaceNormalScale",
        "directionX","secondaryColor","objectBasis","surfaceResponse","diffuseScale","frame","virtualLight","line","tangentSign",
        "lighting","snapshotNormal","primaryTextureFootprint","referenceRasterGrid"};
    // TinyGLTF omits null extras. Retain the authored object so optional typed
    // fields cannot silently turn invalid null values into their defaults.
    if(!material.extras_json_string.empty()) {
        const auto authored=nlohmann::json::parse(material.extras_json_string);
        const auto& object=authored.at("azureRenderMaterial").at("hair").at("projectedRamp");
        for(const auto& field:object.items()) {
            if(std::find(fields.begin(),fields.end(),field.key())==fields.end())
                throw std::invalid_argument("Unknown projectedRamp field: "+field.key());
            if(field.value().is_null())throw std::invalid_argument("Invalid projectedRamp."+field.key());
        }
    }
    for(const auto& field:source.Get<tinygltf::Value::Object>())
        if(std::find(fields.begin(),fields.end(),field.first)==fields.end())
            throw std::invalid_argument("Unknown projectedRamp field: "+field.first);
    const auto scalar=[&](const char* name,float minimum,float maximum) {
        const auto& value=source.Get(name);
        const double number=value.IsNumber()?value.GetNumberAsDouble():std::numeric_limits<double>::quiet_NaN();
        if(!std::isfinite(number)||number<minimum||number>maximum)
            throw std::invalid_argument(std::string("Invalid projectedRamp.")+name);
        return static_cast<float>(number);
    };
    auto& target=result.projectedHairRamp;
    if (source.Has("primaryTextureFootprint")) {
        const auto& footprint = source.Get("primaryTextureFootprint");
        if (!footprint.IsString() || footprint.Get<std::string>() != "axis-diagonal")
            throw std::invalid_argument("Invalid projectedRamp.primaryTextureFootprint");
        target.axisDiagonalPrimaryTextureFootprint = true;
    }
    if (source.Has("referenceRasterGrid")) {
        const auto& grid = source.Get("referenceRasterGrid");
        if (!grid.IsString() || grid.Get<std::string>() != "nearest-8")
            throw std::invalid_argument("Invalid projectedRamp.referenceRasterGrid");
        result.materialFeatures |= MaterialFeatureHairReferenceRasterGrid;
    }
    if(source.Has("snapshotNormal")) {
        const auto& mode=source.Get("snapshotNormal");
        if(!mode.IsString()||(mode.Get<std::string>()!="lighting"&&mode.Get<std::string>()!="material-normal-rg"))
            throw std::invalid_argument("Invalid projectedRamp.snapshotNormal");
        target.materialSnapshotNormal=mode.Get<std::string>()=="material-normal-rg";
    }
    if(source.Has("tangentSign")){
        target.tangentSign=scalar("tangentSign",-1,1);
        if(target.tangentSign!=1&&target.tangentSign!=-1)throw std::invalid_argument("Invalid projectedRamp.tangentSign");
    }
    if(source.Has("line")) {
        const auto& line=source.Get("line");
        const auto raw=nlohmann::json::parse(material.extras_json_string).at("azureRenderMaterial").at("hair").at("projectedRamp").at("line");
        if(!raw.is_object()||raw.size()!=9+(raw.contains("diffuseTarget")?1:0)||!raw.contains("schemaVersion")||!raw.at("schemaVersion").is_number_integer()||raw.at("schemaVersion")!=1
            ||profile.Has("shadowColorLut")||(result.materialFeatures&MaterialFeatureShadowColorLut))
            throw std::invalid_argument("projectedRamp.line requires version 1 and exclusive slot 8 ownership");
        const auto number=[&](const char* name,float minimum,float maximum) {
            if(!raw.contains(name)||!raw.at(name).is_number())throw std::invalid_argument(std::string("Invalid projectedRamp.line.")+name);
            const auto value=raw.at(name).get<double>();
            if(!std::isfinite(value)||value<minimum||value>maximum)throw std::invalid_argument(std::string("Invalid projectedRamp.line.")+name);
            return static_cast<float>(value);
        };
        auto& input=target.line;
        if(raw.contains("diffuseTarget")) {
            const auto& value=raw.at("diffuseTarget");
            if(!value.is_string()||(value!="ambient"&&value!="main-and-ambient"))
                throw std::invalid_argument("Invalid projectedRamp.line.diffuseTarget");
            input.mainDiffuse=value=="main-and-ambient";
        }
        input.frequency=number("frequency",0,65536);input.strandShift=number("strandShift",-1,1);
        input.range=number("range",0,1);input.depth=number("depth",0,1);
        input.alternation=number("alternation",0,1);input.saturation=number("saturation",0,16);
        if(!raw.contains("uvTransform")||!raw.at("uvTransform").is_array()||raw.at("uvTransform").size()!=4)
            throw std::invalid_argument("Invalid projectedRamp.line.uvTransform");
        for(unsigned i=0;i<4;++i){const auto& value=raw.at("uvTransform")[i];
            if(!value.is_number()||!std::isfinite(value.get<double>())||std::abs(value.get<double>())>65536)
                throw std::invalid_argument("Invalid projectedRamp.line.uvTransform");
            input.uvTransform[i]=value.get<float>();}
        if(!line.Has("texture")||!line.Get("texture").IsInt())throw std::invalid_argument("Invalid projectedRamp.line.texture");
        const auto texture=line.Get("texture").Get<int>();
        if(texture<0||static_cast<std::size_t>(texture)>=model.textures.size()||model.textures[texture].source<0
            ||static_cast<std::size_t>(model.textures[texture].source)>=model.images.size())
            throw std::invalid_argument("Invalid projectedRamp.line.texture");
        input.present=true;
        result.textureSettings[8].usage="linear";result.textureSettings[8].colorSpace="linear";
        result.textureSettings[8].wrapU=result.textureSettings[8].wrapV="repeat";
        result.textureSettings[8].mipPolicy="generate";result.textureSettings[8].anisotropy=8;
    }
    if(source.Has("virtualLight")){
        const auto raw=nlohmann::json::parse(material.extras_json_string).at("azureRenderMaterial").at("hair").at("projectedRamp").at("virtualLight");
        if(!raw.is_object()||raw.size()!=3||!raw.at("schemaVersion").is_number_integer()||raw.at("schemaVersion")!=1
            ||!raw.at("blend").is_number()||!std::isfinite(raw.at("blend").get<double>())||raw.at("blend").get<double>()<0||raw.at("blend").get<double>()>1
            ||!raw.at("objectGain").is_number()||!std::isfinite(raw.at("objectGain").get<double>())||raw.at("objectGain").get<double>()<0||raw.at("objectGain").get<double>()>16)
            throw std::invalid_argument("Invalid projectedRamp.virtualLight");
        target.virtualLight=true;target.virtualBlend=raw.at("blend").get<float>();target.objectGain=raw.at("objectGain").get<float>();
    }
    if(source.Has("frame")){
        const auto raw=nlohmann::json::parse(material.extras_json_string).at("azureRenderMaterial").at("hair").at("projectedRamp").at("frame");
        if(!raw.is_object()||raw.size()!=3||!raw.at("schemaVersion").is_number_integer()||raw.at("schemaVersion")!=1
            ||!raw.at("node").is_string()||raw.at("node").get<std::string>().empty()
            ||!raw.at("basis").is_array()||raw.at("basis").size()!=9)throw std::invalid_argument("Invalid projectedRamp.frame");
        auto& frame=target.frame;frame.nodeName=raw.at("node").get<std::string>();
        unsigned found=0;for(std::size_t index=0;index<model.nodes.size();++index)if(model.nodes[index].name==frame.nodeName){frame.node=static_cast<std::uint32_t>(index);++found;}
        if(found!=1)throw std::invalid_argument("projectedRamp.frame requires one unique named node");
        for(unsigned index=0;index<9;++index){const auto& value=raw.at("basis")[index];
            if(!value.is_number()||!std::isfinite(value.get<double>())||std::abs(value.get<double>())>1.0001)throw std::invalid_argument("Invalid projectedRamp.frame basis");frame.basis[index]=value.get<float>();}
        for(unsigned a=0;a<3;++a)for(unsigned b=0;b<3;++b){float dot=0;for(unsigned c=0;c<3;++c)dot+=frame.basis[a*3+c]*frame.basis[b*3+c];
            if(std::abs(dot-(a==b?1.F:0.F))>1e-4F)throw std::invalid_argument("projectedRamp.frame basis must be orthonormal");}
        frame.present=true;
        result.materialFeatures|=MaterialFeatureExplicitHairFrame;
    }
    if(source.Has("surfaceResponse")) {
        const auto& mode=source.Get("surfaceResponse");
        if(!mode.IsString()||(mode.Get<std::string>()!="layered"&&mode.Get<std::string>()!="strand-diffuse"))
            throw std::invalid_argument("Invalid projectedRamp.surfaceResponse");
        target.surfaceResponse=mode.Get<std::string>()=="strand-diffuse"
            ?AssetMaterial::ProjectedHairRamp::SurfaceResponse::StrandDiffuse
            :AssetMaterial::ProjectedHairRamp::SurfaceResponse::Layered;
    }
    if(source.Has("diffuseScale"))target.diffuseScale=scalar("diffuseScale",0,1);
    if(source.Has("lighting")) {
        const auto raw=nlohmann::json::parse(material.extras_json_string).at("azureRenderMaterial").at("hair").at("projectedRamp").at("lighting");
        const std::set<std::string> fields{"schemaVersion","shadowBrightness","shadowSaturation","shadowScale","ambientColor","mainColor","characterVisibility","transparentHighlights","mainBrightnessSaturation"};
        if(!raw.is_object()||!raw.contains("schemaVersion")
            ||!raw.at("schemaVersion").is_number_integer()||raw.at("schemaVersion")!=1
            ||target.surfaceResponse!=AssetMaterial::ProjectedHairRamp::SurfaceResponse::StrandDiffuse
            ||!(result.materialFeatures&MaterialFeatureDiffuseRamp))
            throw std::invalid_argument("Invalid projectedRamp.lighting ownership or version");
        for(const auto& field:raw.items())if(!fields.count(field.key()))throw std::invalid_argument("Unknown projectedRamp.lighting field");
        for(const char* field:{"shadowBrightness","shadowSaturation","shadowScale","ambientColor","mainColor"})
            if(!raw.contains(field))throw std::invalid_argument("Missing projectedRamp.lighting field");
        const auto number=[&](const nlohmann::json& value,float maximum) {
            if(!value.is_number()||!std::isfinite(value.get<double>())||value.get<double>()<0||value.get<double>()>maximum)
                throw std::invalid_argument("Invalid projectedRamp.lighting value");
            return value.get<float>();
        };
        auto& lighting=target.lighting;
        if(raw.contains("mainBrightnessSaturation")) {
            const auto& value=raw.at("mainBrightnessSaturation");
            if(!value.is_boolean())throw std::invalid_argument("projectedRamp.lighting.mainBrightnessSaturation requires a boolean");
            lighting.mainBrightnessSaturation=value.get<bool>();
        }
        if(raw.contains("transparentHighlights")) {
            const auto& value=raw.at("transparentHighlights");
            if(!value.is_boolean()||(value.get<bool>()&&result.alphaMode!=AssetAlphaMode::Blend))
                throw std::invalid_argument("projectedRamp.lighting.transparentHighlights requires a boolean and a transparent receiver");
            lighting.transparentHighlights=value.get<bool>();
        }
        if(raw.contains("characterVisibility"))lighting.characterVisibility=parseCharacterVisibility(
            raw.at("characterVisibility"),"projectedRamp.lighting.characterVisibility");
        lighting.shadowBrightness=number(raw.at("shadowBrightness"),16);
        lighting.shadowSaturation=number(raw.at("shadowSaturation"),16);
        lighting.shadowScale=number(raw.at("shadowScale"),16);
        for(const auto* field:{"ambientColor","mainColor"}) {
            const auto& value=raw.at(field);
            if(!value.is_array()||value.size()!=3)throw std::invalid_argument("Invalid projectedRamp.lighting color");
            auto& color=std::string(field)=="ambientColor"?lighting.ambientColor:lighting.mainColor;
            for(unsigned i=0;i<3;++i)color[i]=number(value[i],64);
        }
        lighting.present=true;
    }
    target.primaryShift=scalar("primaryShift",-1,1);target.secondaryShift=scalar("secondaryShift",-1,1);
    target.intensity=scalar("intensity",0,16);target.secondaryRange=scalar("secondaryRange",0,1);
    target.edgeFade=scalar("edgeFade",0,64);target.specularNormalScale=scalar("specularNormalScale",0,8);
    target.surfaceNormalScale=scalar("surfaceNormalScale",0,8);target.directionX=scalar("directionX",-16,16);
    const auto vector=[&](const char* name,float* destination,unsigned count,float minimum,float maximum) {
        const auto& values=source.Get(name);
        if(!values.IsArray()||values.ArrayLen()!=count)
            throw std::invalid_argument(std::string("Invalid projectedRamp.")+name);
        for(unsigned i=0;i<count;++i) {
            const auto& value=values.Get(i);
            const double number=value.IsNumber()?value.GetNumberAsDouble():std::numeric_limits<double>::quiet_NaN();
            if(!std::isfinite(number)||number<minimum||number>maximum)
                throw std::invalid_argument(std::string("Invalid projectedRamp.")+name);
            destination[i]=static_cast<float>(number);
        }
    };
    vector("secondaryColor",target.secondaryColor.data(),3,0,64);
    vector("objectBasis",target.objectBasis.data(),9,-1,1);
    for(unsigned a=0;a<3;++a)for(unsigned b=a;b<3;++b) {
        float product=0;for(unsigned c=0;c<3;++c)product+=target.objectBasis[a*3+c]*target.objectBasis[b*3+c];
        if(std::abs(product-(a==b?1.F:0.F))>.001F)
            throw std::invalid_argument("projectedRamp.objectBasis must be orthonormal");
    }
    const auto texture=[&](const char* name) {
        const auto& value=source.Get(name);
        const double index=value.IsNumber()?value.GetNumberAsDouble():-1;
        if(!std::isfinite(index)||index<0||std::floor(index)!=index||index>=model.textures.size())
            throw std::invalid_argument(std::string("Invalid projectedRamp texture: ")+name);
        const int image=model.textures[static_cast<std::size_t>(index)].source;
        if(image<0||static_cast<std::size_t>(image)>=model.images.size())
            throw std::invalid_argument("projectedRamp texture has no image");
        return image;
    };
    const int parameterImage=texture("parameterTexture");rampImage=texture("rampTexture");
    target.present=true;
    for(unsigned slot:{5U,7U}) {
        result.textureSettings[slot].usage="linear";result.textureSettings[slot].colorSpace="linear";
    }
    auto& sampler=result.textureSettings[5];sampler.wrapU=sampler.wrapV="clamp";sampler.mipPolicy="none";sampler.anisotropy=1;
    return parameterImage;
}

#include "EyeSurfaceLoader.inc"
#include "OutlineSurfaceLoader.inc"
#include "StylizedToonLoader.inc"

int loadSpecularRamp(const tinygltf::Material& material,const tinygltf::Model& model,
    AssetMaterial& result,int previousImage) {
    if(material.extras_json_string.empty())return previousImage;
    const auto extras=nlohmann::json::parse(material.extras_json_string);
    if(!extras.contains("azureRenderMaterial"))return previousImage;
    const auto& parent=extras.at("azureRenderMaterial");
    if(!parent.contains("specularRamp"))return previousImage;
    const auto& raw=parent.at("specularRamp");
    const std::set<std::string> fields{"schemaVersion","texture","flipV","iridescence","lightingInputs"};
    if(!raw.is_object()||raw.size()!=fields.size())throw std::invalid_argument("Invalid specularRamp fields");
    for(const auto& field:fields)if(!raw.contains(field))throw std::invalid_argument("Missing specularRamp field "+field);
    if(!raw.at("schemaVersion").is_number_integer()||raw.at("schemaVersion")!=1
        ||!raw.at("texture").is_number_integer()||raw.at("texture").get<double>()<0
        ||raw.at("texture").get<double>()>=model.textures.size()||!raw.at("flipV").is_boolean()
        ||!raw.at("lightingInputs").is_string()||raw.at("lightingInputs")!="host-main-light")
        throw std::invalid_argument("Invalid specularRamp contract");
    if(parent.at("schemaVersion")!=2||!parent.contains("nprDiffuse")
        ||(result.materialClass!=AssetMaterialClass::Generic&&result.materialClass!=AssetMaterialClass::Fabric
            &&result.materialClass!=AssetMaterialClass::Metal)
        ||previousImage>=0||(result.materialFeatures&MaterialFeatureFaceSdfEligible)
        ||parent.contains("surface")||parent.contains("composite")||parent.contains("sceneRefraction")
        ||result.transmission!=0||result.thickness!=0)
        throw std::invalid_argument("Incompatible specularRamp material owners");
    const auto number=[&](const char* name,double maximum){const auto& value=raw.at(name);
        if(!value.is_number()||!std::isfinite(value.get<double>())||value.get<double>()<0||value.get<double>()>maximum)
            throw std::invalid_argument(std::string("Invalid specularRamp.")+name);
        return value.get<float>();};
    result.specularRamp={true,raw.at("flipV").get<bool>(),number("iridescence",1)};
    const int image=model.textures.at(raw.at("texture").get<std::size_t>()).source;
    if(image<0||static_cast<std::size_t>(image)>=model.images.size())throw std::invalid_argument("specularRamp requires a valid image");
    auto& sampler=result.textureSettings[5];sampler.usage=sampler.colorSpace="linear";sampler.filter="linear";
    sampler.wrapU=sampler.wrapV="clamp";sampler.mipPolicy="none";
    sampler.mipFilter=azurerender::TextureImportSettings::MipFilter::Nearest;sampler.anisotropy=1;sampler.mipBias=0;
    return image;
}

AssetMaterial loadMaterial(
    const tinygltf::Model& model,
    const tinygltf::Material* material,const AuthoredImageMips* authored=nullptr,
    const std::vector<nlohmann::json>* imageSettings=nullptr) {
    AssetMaterial result;
    int baseColorImage = -1;
    int normalImage = -1;
    int metallicRoughnessImage = -1;
    int specularEmissiveImage = -1;
    int styleMaskImage = -1;
    int matcapImage = -1;
    int hairDataImage = -1;
    bool positiveHairNormalY=false;
    int faceSdfImage = -1;
    int projectedHairParameterImage=-1;
    int projectedHairLineImage=-1;
    int shadowColorLutImage=-1;
    int unlitCoverageImage=-1;
    int independentCoverageTexture=-1;
    std::array<double, 4> factor{1.0, 1.0, 1.0, 1.0};
    if (material != nullptr) {
        loadMaterialProfile(*material, result);
        if (material->extras.IsObject() && material->extras.Has("azureProbeAnchor")) {
            const auto& node = material->extras.Get("azureProbeAnchor");
            if (!result.stylizedToon || !node.IsInt() || node.Get<int>() < 0 ||
                static_cast<std::size_t>(node.Get<int>()) >= model.nodes.size())
                throw std::invalid_argument("azureProbeAnchor requires a stylizedToon mesh node index");
            azurerender::bindProbeAnchor(result, static_cast<std::uint32_t>(node.Get<int>()));
        }
        const auto scalar=[&](const char* extension,const char* field,float fallback){
            const auto it=material->extensions.find(extension);if(it==material->extensions.end()||!it->second.Has(field))return fallback;
            const auto& v=it->second.Get(field);if(!v.IsNumber()||!std::isfinite(v.GetNumberAsDouble()))throw std::runtime_error("Invalid physical material field");return static_cast<float>(v.GetNumberAsDouble());};
        result.transmission=scalar("KHR_materials_transmission","transmissionFactor",0);
        result.ior=scalar("KHR_materials_ior","ior",1.5F);result.thickness=scalar("KHR_materials_volume","thicknessFactor",0);
        result.attenuationDistance=scalar("KHR_materials_volume","attenuationDistance",0);
        if(result.transmission<0||result.transmission>1||result.ior<1||result.ior>3||result.thickness<0||result.attenuationDistance<0)throw std::runtime_error("Physical material parameter outside supported range");
        const auto volume=material->extensions.find("KHR_materials_volume");
        if(volume!=material->extensions.end()&&volume->second.Has("attenuationColor")){
            const auto& color=volume->second.Get("attenuationColor");if(!color.IsArray()||color.ArrayLen()!=3)throw std::runtime_error("Invalid attenuation color");
            for(unsigned channel=0;channel<3;++channel){if(!color.Get(static_cast<int>(channel)).IsNumber())throw std::runtime_error("Invalid attenuation channel");result.attenuationColor[channel]=static_cast<float>(color.Get(static_cast<int>(channel)).GetNumberAsDouble());if(result.attenuationColor[channel]<0||result.attenuationColor[channel]>1)throw std::runtime_error("Attenuation color outside unit range");}
        }
        const auto transmission=material->extensions.find("KHR_materials_transmission");
        if(transmission!=material->extensions.end()&&transmission->second.Has("transmissionTexture")){
            const auto& info=transmission->second.Get("transmissionTexture");const int texture=info.Get("index").GetNumberAsInt();
            if(info.Has("texCoord")&&info.Get("texCoord").GetNumberAsInt()!=0)throw std::runtime_error("Transmission requires texture coordinates zero");
            result.transmissionPixels=decodeImageRgba(model,model.textures.at(static_cast<std::size_t>(texture)).source,{1,1,1,1},result.transmissionWidth,result.transmissionHeight,false,authored,nullptr);
        }
        for(const auto& extension:material->extensions)if(extension.first!="KHR_materials_transmission"&&extension.first!="KHR_materials_volume"&&extension.first!="KHR_materials_ior"&&extension.first!="KHR_materials_emissive_strength")
            azurerender::RuntimeDiagnostics::instance().warning("asset","Unsupported material extension: "+extension.first);

        const auto& sourceFactor = material->pbrMetallicRoughness.baseColorFactor;
        if (sourceFactor.size() == 4) {
            std::copy(sourceFactor.begin(), sourceFactor.end(), factor.begin());
        }
        const int baseColorTexture = material->pbrMetallicRoughness.baseColorTexture.index;
        if (baseColorTexture >= 0) {
            baseColorImage =
                model.textures.at(static_cast<std::size_t>(baseColorTexture)).source;
        }
        const int normalTexture = material->normalTexture.index;
        if (normalTexture >= 0) {
            normalImage = model.textures.at(static_cast<std::size_t>(normalTexture)).source;
        }
        const int metallicRoughnessTexture =
            material->pbrMetallicRoughness.metallicRoughnessTexture.index;
        if (metallicRoughnessTexture >= 0) {
            metallicRoughnessImage = model.textures.at(
                static_cast<std::size_t>(metallicRoughnessTexture)).source;
        }
        const int emissiveTexture = material->emissiveTexture.index;
        if (emissiveTexture >= 0) {
            specularEmissiveImage =
                model.textures.at(static_cast<std::size_t>(emissiveTexture)).source;
        }
        const int styleMaskTexture = material->occlusionTexture.index;
        if (styleMaskTexture >= 0) {
            styleMaskImage =
                model.textures.at(static_cast<std::size_t>(styleMaskTexture)).source;
        }
        if (material->emissiveFactor.size() == 3) {
            result.emissiveStrength = static_cast<float>(std::max({
                material->emissiveFactor[0],
                material->emissiveFactor[1],
                material->emissiveFactor[2],
            }));
            if (result.emissiveStrength > 0.0F) {
                result.materialFeatures |= MaterialFeatureEmissiveMask;
            }
        }
        result.aoColor =
            readMaterialColorExtra(material->extras, "afterglowAoColor");
        result.lamShadowColor =
            readMaterialColorExtra(material->extras, "afterglowLamShadowColor");
        result.matcapColor =
            readMaterialColorExtra(material->extras, "afterglowMatcapColor");
        result.hairParameters = readMaterialVectorExtra(
            material->extras,
            "afterglowHairParameters",
            result.hairParameters);
        if(result.materialClass==AssetMaterialClass::Hair && result.materialProfileVersion<2)
            result.hairParameters[3]=.1F;
        if(material->extras.IsObject() && material->extras.Has("azureRenderMaterial")){
            const auto& p=material->extras.Get("azureRenderMaterial");
            const auto typedTexture=[&](const tinygltf::Value& owner,const char* field) {
                const double index=owner.Has(field)&&owner.Get(field).IsNumber()?owner.Get(field).GetNumberAsDouble():-1;
                if(!std::isfinite(index)||std::floor(index)!=index||index<0||index>=model.textures.size())
                    throw std::runtime_error(std::string("Invalid character texture: ")+field+" for "+result.name);
                const int image=model.textures[static_cast<std::size_t>(index)].source;
                if(image<0||static_cast<std::size_t>(image)>=model.images.size())
                    throw std::runtime_error("Character texture has no image for "+result.name);
                return image;
            };
            if(p.Has("diffuseRamp")) {
                const auto& ramp=p.Get("diffuseRamp");
                if(!ramp.IsObject()||!ramp.Has("schemaVersion")||!ramp.Get("schemaVersion").IsNumber()
                    ||ramp.Get("schemaVersion").GetNumberAsDouble()!=1
                    ||!(result.materialFeatures&MaterialFeatureDiffuseRamp)
                    ||result.materialClass==AssetMaterialClass::Face||p.Has("faceSdf"))
                    throw std::runtime_error("Invalid diffuseRamp profile for "+result.name);
                for(const auto& field:ramp.Get<tinygltf::Value::Object>())
                    if(field.first!="schemaVersion"&&field.first!="texture")throw std::runtime_error("Unknown diffuseRamp field");
                styleMaskImage=typedTexture(ramp,"texture");
                result.textureSettings[4].mipPolicy="none";
                result.textureSettings[4].wrapU=result.textureSettings[4].wrapV="clamp";
                result.textureSettings[4].anisotropy=1;
            } else if(result.materialFeatures&MaterialFeatureDiffuseRamp)
                throw std::runtime_error("diffuse-ramp requires a profile for "+result.name);
            if(p.Has("hair")){
                const auto& h=p.Get("hair");
                if(!h.IsObject() || !h.Has("power") || !h.Has("strength") || !h.Has("rampRow") || !h.Has("strandShift"))
                    throw std::runtime_error("Incomplete hair profile: "+result.name);
                const char* fields[]={"power","strength","rampRow","strandShift"};
                for(unsigned i=0;i<4;++i){if(!h.Get(fields[i]).IsNumber())throw std::runtime_error("Hair profile requires numeric fields");result.hairParameters[i]=static_cast<float>(h.Get(fields[i]).GetNumberAsDouble());}
                auto& v=result.hairParameters;
                if(!std::isfinite(v[0]) || v[0]<1 || v[0]>2048 || !std::isfinite(v[1]) || v[1]<0 || v[1]>4 || !std::isfinite(v[2]) || v[2]<0 || v[2]>9 || std::floor(v[2])!=v[2] || !std::isfinite(v[3]) || std::abs(v[3])>1)
                    throw std::runtime_error("Hair profile is outside supported ranges");
                if(h.Has("cameraOffset")){
                    const auto& offset=h.Get("cameraOffset");
                    if(!offset.IsArray() || offset.ArrayLen()!=3)throw std::runtime_error("Hair cameraOffset requires three components");
                    for(unsigned i=0;i<3;++i){if(!offset.Get(i).IsNumber())throw std::runtime_error("Hair cameraOffset must be numeric");result.hairViewParameters[i]=static_cast<float>(offset.Get(i).GetNumberAsDouble());}
                }
                if(h.Has("upperLimit")){if(!h.Get("upperLimit").IsNumber())throw std::runtime_error("Hair upperLimit must be numeric");result.hairViewParameters[3]=static_cast<float>(h.Get("upperLimit").GetNumberAsDouble());}
                for(float value:result.hairViewParameters)if(!std::isfinite(value)||std::abs(value)>16)throw std::runtime_error("Hair view profile is outside supported ranges");
                if(result.hairViewParameters[3]<=0)throw std::runtime_error("Hair highlight limit must be positive");
                if(h.Has("dataTexture")) {
                    if(result.materialClass!=AssetMaterialClass::Hair||!(result.materialFeatures&MaterialFeatureHairAnisotropy))
                        throw std::runtime_error("hair.dataTexture requires hair anisotropy");
                    hairDataImage=typedTexture(h,"dataTexture");
                    if(h.Has("dataNormalY")) {
                        if(!h.Get("dataNormalY").IsString())throw std::runtime_error("hair.dataNormalY requires a direction");
                        const auto direction=h.Get("dataNormalY").Get<std::string>();
                        if(direction!="positive"&&direction!="negative")throw std::runtime_error("Invalid hair.dataNormalY direction");
                        positiveHairNormalY=direction=="positive";
                    }
                } else if(h.Has("dataNormalY"))throw std::runtime_error("hair.dataNormalY requires dataTexture");
            }
        }
        if (
            material->extras.IsObject()
            && material->extras.Has("afterglowMatcapTexture")) {
            const tinygltf::Value& matcapTexture =
                material->extras.Get("afterglowMatcapTexture");
            if (matcapTexture.IsNumber()) {
                const int textureIndex =
                    static_cast<int>(matcapTexture.GetNumberAsDouble());
                if (
                    textureIndex >= 0
                    && static_cast<std::size_t>(textureIndex)
                        < model.textures.size()) {
                    matcapImage =
                        model.textures[static_cast<std::size_t>(textureIndex)].source;
                }
            }
        }
        if (
            material->extras.IsObject()
            && material->extras.Has("afterglowHairDataTexture")) {
            const tinygltf::Value& hairDataTexture =
                material->extras.Get("afterglowHairDataTexture");
            if (hairDataTexture.IsNumber()) {
                const int textureIndex =
                    static_cast<int>(hairDataTexture.GetNumberAsDouble());
                if (
                    textureIndex >= 0
                    && static_cast<std::size_t>(textureIndex)
                        < model.textures.size()) {
                    hairDataImage =
                        model.textures[static_cast<std::size_t>(textureIndex)].source;
                }
            }
        }
        if (material->extras.IsObject()
            && material->extras.Has("azureRenderMaterial")) {
            const tinygltf::Value& profile =
                material->extras.Get("azureRenderMaterial");
            if (profile.IsObject() && profile.Has("hair") && profile.Get("hair").Has("rampTexture")) {
                const auto& ramp=profile.Get("hair").Get("rampTexture");
                const double index=ramp.IsNumber()?ramp.GetNumberAsDouble():-1;
                if (!std::isfinite(index) || std::floor(index)!=index || index<0 || index>=model.textures.size()
                    || result.materialClass!=AssetMaterialClass::Hair || !(result.materialFeatures&MaterialFeatureHairRamp)) {
                    throw std::runtime_error("Invalid hair.rampTexture for "+result.name);
                }
                // Hair ramp and matcap are exclusive material-class uses of this slot.
                matcapImage=model.textures[static_cast<std::size_t>(index)].source;
            }
            if (profile.IsObject() && profile.Has("faceSdf")) {
                const tinygltf::Value& faceSdf = profile.Get("faceSdf");
                if (!faceSdf.IsObject()) {
                    throw std::runtime_error(
                        "azureRenderMaterial.faceSdf must be an object for "
                        + result.name);
                }
                if ((result.materialFeatures
                     & MaterialFeatureFaceSdfEligible) == 0) {
                    throw std::runtime_error(
                        "faceSdf requires the face-sdf-eligible feature for "
                        + result.name);
                }
                const auto requireNumber = [&](const char* key) -> int {
                    if (!faceSdf.Has(key) || !faceSdf.Get(key).IsNumber()) {
                        throw std::runtime_error(
                            std::string("faceSdf.") + key
                            + " must be a number for " + result.name);
                    }
                    const double value =
                        faceSdf.Get(key).GetNumberAsDouble();
                    if (!std::isfinite(value) || std::floor(value) != value
                        || value < static_cast<double>(
                            std::numeric_limits<int>::min())
                        || value > static_cast<double>(
                            std::numeric_limits<int>::max())) {
                        throw std::runtime_error(
                            std::string("faceSdf.") + key
                            + " must be an integer for " + result.name);
                    }
                    return static_cast<int>(value);
                };
                const auto requireString = [&](const char* key) -> std::string {
                    if (!faceSdf.Has(key) || !faceSdf.Get(key).IsString()) {
                        throw std::runtime_error(
                            std::string("faceSdf.") + key
                            + " must be a string for " + result.name);
                    }
                    return faceSdf.Get(key).Get<std::string>();
                };
                const int sdfVersion=requireNumber("schemaVersion");
                if(faceSdf.Has("maskSampling")) {
                    const auto& value=faceSdf.Get("maskSampling");
                    if(sdfVersion!=2||!value.IsString()||value.Get<std::string>()!="authored-mip")
                        throw std::invalid_argument(result.name+" invalid faceSdf.maskSampling");
                    result.faceSdf.authoredMaskMip=true;
                }
                if(sdfVersion!=2&&faceSdf.Has("highlight"))
                    throw std::invalid_argument(result.name+" faceSdf.highlight requires faceSdf version two");
                if (sdfVersion!=1 && sdfVersion!=2) {
                    throw std::runtime_error(
                        "Unsupported faceSdf schemaVersion for "
                        + result.name);
                }
                const int textureIndex = requireNumber("texture");
                if (textureIndex < 0
                    || static_cast<std::size_t>(textureIndex)
                        >= model.textures.size()) {
                    throw std::runtime_error(
                        "faceSdf.texture is out of range for " + result.name);
                }
                faceSdfImage = model.textures[
                    static_cast<std::size_t>(textureIndex)].source;
                if (faceSdfImage < 0
                    || static_cast<std::size_t>(faceSdfImage)
                        >= model.images.size()) {
                    throw std::runtime_error(
                        "faceSdf.texture has no valid image for "
                        + result.name);
                }
                if (requireNumber("texCoord") != 0) {
                    throw std::runtime_error(
                        "Face SDF supports only TEXCOORD_0 for "
                        + result.name);
                }
                result.faceSdf.schemaVersion=static_cast<std::uint32_t>(sdfVersion);
                if(sdfVersion==2) {
                    if(result.materialClass!=AssetMaterialClass::Face || result.materialProfileVersion!=2)
                        throw std::runtime_error("Face SDF v2 requires a version 2 face material for "+result.name);
                    const auto imageFor=[&](const char* key){const int index=requireNumber(key);
                        if(index<0 || static_cast<std::size_t>(index)>=model.textures.size())
                            throw std::runtime_error(std::string("Invalid faceSdf.")+key+" for "+result.name);
                        const int image=model.textures[static_cast<std::size_t>(index)].source;
                        if(image<0 || static_cast<std::size_t>(image)>=model.images.size())
                            throw std::runtime_error(std::string("Missing faceSdf.")+key+" image for "+result.name);
                        return image;};
                    styleMaskImage=imageFor("maskTexture");matcapImage=imageFor("rampTexture");
                    if(faceSdf.Has("highlight")) {
                        const auto& source=faceSdf.Get("highlight");
                        const auto fail=[&](){throw std::invalid_argument(result.name+" invalid faceSdf.highlight");};
                        if(!source.IsObject()||source.Keys().size()!=3||!source.Has("schemaVersion")
                            ||!source.Get("schemaVersion").IsInt()||source.Get("schemaVersion").GetNumberAsInt()!=1
                            ||!source.Has("texture")||!source.Get("texture").IsInt()||!source.Has("viewOffset")
                            ||!source.Get("viewOffset").IsArray()||source.Get("viewOffset").ArrayLen()!=2)
                            fail();
                        const int index=source.Get("texture").GetNumberAsInt();
                        if(index<0||static_cast<std::size_t>(index)>=model.textures.size()
                            ||emissiveTexture>=0||result.emissiveStrength!=0.F
                            ||(result.materialFeatures&MaterialFeatureEmissiveMask))
                            fail();
                        specularEmissiveImage=model.textures[static_cast<std::size_t>(index)].source;
                        if(specularEmissiveImage<0||static_cast<std::size_t>(specularEmissiveImage)>=model.images.size())
                            fail();
                        auto& highlight=result.faceSdf.highlight;
                        for(int axis=0;axis<2;++axis) {
                            const auto& value=source.Get("viewOffset").Get(axis);
                            if(!value.IsNumber()||!std::isfinite(value.GetNumberAsDouble())
                                ||std::abs(value.GetNumberAsDouble())>1.0)fail();
                            highlight.viewOffset[static_cast<std::size_t>(axis)]=static_cast<float>(value.GetNumberAsDouble());
                        }
                        highlight.present=true;
                        auto& settings=result.textureSettings[3];
                        settings.usage="linear";
                        settings.colorSpace="linear";
                        settings.anisotropy=1;
                        settings.mipBias=-1.F;
                        settings.mipFilter=azurerender::TextureImportSettings::MipFilter::Nearest;
                    }
                    if(!faceSdf.Has("headBasis")||!faceSdf.Get("headBasis").IsArray()||faceSdf.Get("headBasis").ArrayLen()!=9)
                        throw std::runtime_error("faceSdf.headBasis requires nine numbers for "+result.name);
                    for(std::size_t i=0;i<9;++i){const auto& v=faceSdf.Get("headBasis").Get(static_cast<int>(i));
                        if(!v.IsNumber()||!std::isfinite(v.GetNumberAsDouble())||std::abs(v.GetNumberAsDouble())>1.0001)
                            throw std::runtime_error("Invalid faceSdf.headBasis value for "+result.name);
                        result.faceSdf.headBasis[i]=static_cast<float>(v.GetNumberAsDouble());}
                    for(unsigned a=0;a<3;++a)for(unsigned b=0;b<3;++b){float d=0;
                        for(unsigned c=0;c<3;++c)d+=result.faceSdf.headBasis[a*3+c]*result.faceSdf.headBasis[b*3+c];
                        if(std::abs(d-(a==b?1.F:0.F))>1e-4F)throw std::runtime_error("faceSdf.headBasis must be orthonormal for "+result.name);}
                    result.hairParameters={0,0,0,0};
                    if(faceSdf.Has("lightAdjustment")) {
                        const auto& adjustment=faceSdf.Get("lightAdjustment");
                        if(!adjustment.IsArray()||adjustment.ArrayLen()!=3)throw std::runtime_error("faceSdf.lightAdjustment requires three numbers");
                        for(int i=0;i<3;++i){const auto& v=adjustment.Get(i);
                            if(!v.IsNumber()||!std::isfinite(v.GetNumberAsDouble())||v.GetNumberAsDouble()<(i==0?0.:-1.)||v.GetNumberAsDouble()>1.)
                                throw std::runtime_error("Invalid faceSdf.lightAdjustment value for "+result.name);
                            result.hairParameters[static_cast<std::size_t>(i)]=static_cast<float>(v.GetNumberAsDouble());}
                    }
                    result.materialFeatures|=MaterialFeatureDualFaceSdf;
                    result.textureSettings[5].usage="linear";result.textureSettings[5].colorSpace="linear";
                    for(const unsigned slot:{4U,5U,7U}) {
                        result.textureSettings[slot].wrapU="clamp";result.textureSettings[slot].wrapV="clamp";
                        result.textureSettings[slot].mipPolicy="none";
                    }
                    if(result.faceSdf.authoredMaskMip) {
                        auto& settings=result.textureSettings[4];
                        settings.filter="linear";
                        settings.magFilter=azurerender::TextureImportSettings::MagFilter::Linear;
                        settings.colorSpace="linear";
                        settings.anisotropy=1;
                        settings.mipPolicy="generate";
                        settings.mipBias=-1.F;
                        settings.mipFilter=azurerender::TextureImportSettings::MipFilter::Nearest;
                    }
                } else {
                const std::string channel = requireString("channel");
                const auto parseChannel = [&](const std::string& value,
                                              const char* key) {
                    if (value == "r") return AssetFaceSdfChannel::Red;
                    if (value == "g") return AssetFaceSdfChannel::Green;
                    if (value == "b") return AssetFaceSdfChannel::Blue;
                    if (value == "a") return AssetFaceSdfChannel::Alpha;
                    throw std::runtime_error(
                        std::string("Unknown faceSdf.") + key
                        + " for " + result.name);
                };
                result.faceSdf.channel = parseChannel(channel, "channel");
                result.faceSdf.maskChannel = parseChannel(
                    requireString("maskChannel"),
                    "maskChannel");
                if (!faceSdf.Has("shadowOnLowValues")
                    || !faceSdf.Get("shadowOnLowValues").IsBool()) {
                    throw std::runtime_error(
                        "faceSdf.shadowOnLowValues must be boolean for "
                        + result.name);
                }
                result.faceSdf.shadowOnLowValues =
                    faceSdf.Get("shadowOnLowValues").Get<bool>();
                const std::string horizontalAxis =
                    requireString("horizontalAxis");
                if (horizontalAxis == "left-to-right") {
                    result.faceSdf.mirrorHorizontal = false;
                } else if (horizontalAxis == "right-to-left") {
                    result.faceSdf.mirrorHorizontal = true;
                } else {
                    throw std::runtime_error(
                        "Unknown faceSdf.horizontalAxis for " + result.name);
                }
                }
                result.faceSdf.headNodeName = requireString("headNode");
                std::optional<std::uint32_t> headNode;
                for (std::size_t nodeIndex = 0;
                     nodeIndex < model.nodes.size();
                     ++nodeIndex) {
                    if (model.nodes[nodeIndex].name
                        != result.faceSdf.headNodeName) {
                        continue;
                    }
                    if (headNode.has_value()) {
                        throw std::runtime_error(
                            "faceSdf.headNode is not unique for "
                            + result.name);
                    }
                    headNode = static_cast<std::uint32_t>(nodeIndex);
                }
                if (!headNode.has_value()) {
                    throw std::runtime_error(
                        "faceSdf.headNode does not resolve for "
                        + result.name);
                }
                result.faceSdf.headNode = *headNode;
                result.faceSdf.present = true;
            }
        }
        result.alphaCutoff = static_cast<float>(material->alphaCutoff);
        result.doubleSided = material->doubleSided;
        if (material->alphaMode == "MASK") {
            result.alphaMode = AssetAlphaMode::Mask;
        } else if (material->alphaMode == "BLEND") {
            result.alphaMode = AssetAlphaMode::Blend;
        }
        loadUnlitSurface(*material,model,result,baseColorImage,styleMaskImage,unlitCoverageImage,specularEmissiveImage);
        loadMaterialComposite(*material,result);
        if(!material->extras_json_string.empty()) {
            const auto extras=nlohmann::json::parse(material->extras_json_string);
            if(extras.contains("azureRenderMaterial")&&extras.at("azureRenderMaterial").contains("coverageTexture")) {
                const auto& value=extras.at("azureRenderMaterial").at("coverageTexture");
                if(!value.is_object()||!value.contains("schemaVersion")||!value.at("schemaVersion").is_number_integer()
                    ||(value.at("schemaVersion")!=1&&value.at("schemaVersion")!=2)
                    ||!value.contains("texture")||!value.at("texture").is_number_integer())
                    throw std::invalid_argument("coverageTexture requires schemaVersion one or two and an integer texture index");
                const bool ellipse=value.at("schemaVersion")==2;
                if(ellipse&&(!value.contains("lodPolicy")||value.at("lodPolicy")!="ellipse-major"))
                    throw std::invalid_argument("coverageTexture schemaVersion two requires lodPolicy ellipse-major");
                for(const auto& field:value.items())if(field.key()!="schemaVersion"&&field.key()!="texture"&&field.key()!="channel"
                    &&(!ellipse||field.key()!="lodPolicy"))
                    throw std::invalid_argument("coverageTexture has an unknown field");
                const auto index=value.at("texture").get<std::int64_t>();
                if(index<0||static_cast<std::uint64_t>(index)>=model.textures.size())
                    throw std::invalid_argument("coverageTexture texture index is outside the source table");
                if(value.contains("channel")&&(!value.at("channel").is_string()
                    ||(value.at("channel")!="red"&&value.at("channel")!="alpha")))
                    throw std::invalid_argument("coverageTexture requires red or alpha");
                result.coverageTexture={true,value.value("channel",std::string("red"))=="red"
                    ?AssetMaterial::CoverageTexture::Channel::Red:AssetMaterial::CoverageTexture::Channel::Alpha};
                if(ellipse){
                    result.coverageTexture.lodPolicy=AssetMaterial::CoverageTexture::LodPolicy::EllipseMajor;
                    result.materialFeatures|=MaterialFeatureEllipseMajorCoverage;
                }
                if(metallicRoughnessImage>=0)throw std::invalid_argument("coverageTexture conflicts with metallicRoughnessTexture");
                independentCoverageTexture=static_cast<int>(index);
                metallicRoughnessImage=model.textures.at(static_cast<std::size_t>(index)).source;
                if(metallicRoughnessImage<0||static_cast<std::size_t>(metallicRoughnessImage)>=model.images.size())
                    throw std::invalid_argument("coverageTexture has no source image");
                result.materialFeatures|=MaterialFeatureIndependentCoverage;
                result.textureSettings[2].usage="mask";
            }
        }
        const int distortionImage=loadSceneRefraction(*material,model,result,hairDataImage);
        if(distortionImage>=0)styleMaskImage=distortionImage;
        projectedHairParameterImage=loadProjectedHairRamp(*material,model,result,matcapImage);
        loadEyeSurface(*material,model,result,styleMaskImage,matcapImage);
        loadOutlineSurface(*material,model,result,imageSettings);
        matcapImage=loadSpecularRamp(*material,model,result,matcapImage);
        result.styleMaskTexturePresent = styleMaskImage >= 0;
        loadLightmap(*material, model, result, styleMaskImage);
    }

    if (baseColorImage >= 0) {
        result.baseColorPixels = decodeImageRgba(
            model,
            baseColorImage,
            {1.0, 1.0, 1.0, 1.0},
            result.baseColorWidth,
            result.baseColorHeight,true,authored,&result.authoredMipLevels[0]);
    } else {
        result.baseColorWidth = 2;
        result.baseColorHeight = 2;
        result.baseColorPixels.resize(16);
        for (std::size_t pixel = 0; pixel < 4; ++pixel) {
            for (std::size_t channel = 0; channel < 4; ++channel) {
                const double value = std::clamp(factor[channel], 0.0, 1.0);
                const double encoded = channel == 3 ? value : (value <= 0.0031308
                    ? 12.92 * value : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055);
                result.baseColorPixels[pixel * 4 + channel] =
                    static_cast<std::uint8_t>(
                        std::round(std::clamp(encoded, 0.0, 1.0) * 255.0));
            }
        }
    }

    if (baseColorImage >= 0) {
        for (std::size_t i = 0; i < result.baseColorPixels.size(); ++i) {
            if (factor[i % 4] == 1.0) continue;
            const double value = result.baseColorPixels[i] / 255.0;
            const double linear = i % 4 == 3 ? value : (value <= .04045 ? value / 12.92 : std::pow((value + .055) / 1.055, 2.4));
            const double scaled = linear * std::clamp(factor[i % 4], 0.0, 1.0);
            const double encoded = i % 4 == 3 ? scaled : (scaled <= .0031308 ? scaled * 12.92 : 1.055 * std::pow(scaled, 1.0 / 2.4) - .055);
            result.baseColorPixels[i] = static_cast<std::uint8_t>(std::round(std::clamp(encoded, 0.0, 1.0) * 255.0));
        }
    }
    result.normalTexturePresent = normalImage >= 0;
    result.normalXYDeadZone = normalXYThreshold(material, result.normalTexturePresent);
    if (normalImage >= 0) {
        constexpr std::array<double, 4> kNoFactor{1.0, 1.0, 1.0, 1.0};
        result.normalPixels = decodeImageRgba(
            model,
            normalImage,
            kNoFactor,
            result.normalWidth,
            result.normalHeight,false,authored,&result.authoredMipLevels[1],true);
    } else {
        result.normalWidth = 2;
        result.normalHeight = 2;
        result.normalPixels = {
            128, 128, 255, 255, 128, 128, 255, 255,
            128, 128, 255, 255, 128, 128, 255, 255,
        };
    }
    if (metallicRoughnessImage >= 0) {
        constexpr std::array<double, 4> kNoFactor{1.0, 1.0, 1.0, 1.0};
        result.metallicRoughnessPixels = decodeImageRgba(
            model,
            metallicRoughnessImage,
            kNoFactor,
            result.metallicRoughnessWidth,
            result.metallicRoughnessHeight,false,authored,&result.authoredMipLevels[2]);
    } else {
        result.metallicRoughnessWidth = 2;
        result.metallicRoughnessHeight = 2;
        result.metallicRoughnessPixels = {
            255, 191, 0, 255, 255, 191, 0, 255,
            255, 191, 0, 255, 255, 191, 0, 255,
        };
    }
    const double roughnessFactor = material ? material->pbrMetallicRoughness.roughnessFactor : 1.0;
    const double metallicFactor = material ? material->pbrMetallicRoughness.metallicFactor : 1.0;
    for (std::size_t i = 0; i < result.metallicRoughnessPixels.size(); i += 4) {
        if(result.coverageTexture.present) {
            const auto channel=result.coverageTexture.channel==AssetMaterial::CoverageTexture::Channel::Red?0U:3U;
            result.metallicRoughnessPixels[i+3]=result.metallicRoughnessPixels[i+channel];
            // RGB retains the texture-free physical factors at every authored level.
            result.metallicRoughnessPixels[i]=255;
            result.metallicRoughnessPixels[i+1]=255;
            result.metallicRoughnessPixels[i+2]=255;
        }
        result.metallicRoughnessPixels[i+1] = static_cast<std::uint8_t>(std::round((metallicRoughnessImage >= 0 ? result.metallicRoughnessPixels[i+1] : 255) * std::clamp(roughnessFactor, 0.0, 1.0)));
        result.metallicRoughnessPixels[i+2] = static_cast<std::uint8_t>(std::round((metallicRoughnessImage >= 0 ? result.metallicRoughnessPixels[i+2] : 255) * std::clamp(metallicFactor, 0.0, 1.0)));
    }
    if (material && normalImage >= 0 && material->normalTexture.scale != 1.0) {
        for (std::size_t i=0;i<result.normalPixels.size();i+=4) {
            double x=(result.normalPixels[i]/255.0*2-1)*material->normalTexture.scale;
            double y=(result.normalPixels[i+1]/255.0*2-1)*material->normalTexture.scale;
            double z=result.normalPixels[i+2]/255.0*2-1;
            const double length=std::max(std::sqrt(x*x+y*y+z*z),1e-8);
            result.normalPixels[i]=static_cast<std::uint8_t>(std::round((x/length*.5+.5)*255));
            result.normalPixels[i+1]=static_cast<std::uint8_t>(std::round((y/length*.5+.5)*255));
            result.normalPixels[i+2]=static_cast<std::uint8_t>(std::round((z/length*.5+.5)*255));
        }
    }
    if (specularEmissiveImage >= 0) {
        constexpr std::array<double, 4> kNoFactor{1.0, 1.0, 1.0, 1.0};
        result.specularEmissivePixels = decodeImageRgba(
            model,
            specularEmissiveImage,
            kNoFactor,
            result.specularEmissiveWidth,
            result.specularEmissiveHeight,true,authored,&result.authoredMipLevels[3]);
    } else {
        result.specularEmissiveWidth = 2;
        result.specularEmissiveHeight = 2;
        result.specularEmissivePixels = {
            0, 0, 0, 255, 0, 0, 0, 255,
            0, 0, 0, 255, 0, 0, 0, 255,
        };
    }
    if(material&&result.emissiveStrength>0){
        for(std::size_t i=0;i<result.specularEmissivePixels.size();++i){const unsigned channel=static_cast<unsigned>(i%4);if(channel==3)continue;
            double value=specularEmissiveImage>=0?result.specularEmissivePixels[i]/255.:1.;value=value<=.04045?value/12.92:std::pow((value+.055)/1.055,2.4);
            value*=material->emissiveFactor[channel]/result.emissiveStrength;value=value<=.0031308?value*12.92:1.055*std::pow(value,1/2.4)-.055;
            result.specularEmissivePixels[i]=static_cast<std::uint8_t>(std::round(std::clamp(value,0.,1.)*255));}
        const auto strength=material->extensions.find("KHR_materials_emissive_strength");if(strength!=material->extensions.end()&&strength->second.Has("emissiveStrength"))result.emissiveStrength*=static_cast<float>(strength->second.Get("emissiveStrength").GetNumberAsDouble());
    }
    if (styleMaskImage >= 0) {
        constexpr std::array<double, 4> kNoFactor{1.0, 1.0, 1.0, 1.0};
        result.styleMaskPixels = decodeImageRgba(
            model,
            styleMaskImage,
            kNoFactor,
            result.styleMaskWidth,
            result.styleMaskHeight,false,authored,&result.authoredMipLevels[4]);
        if(result.faceSdf.authoredMaskMip&&result.authoredMipLevels[4]<2)
            throw std::invalid_argument(result.name+" faceSdf.maskSampling requires authored mip levels");
        if((result.materialFeatures&MaterialFeatureDiffuseRamp)
            &&(result.styleMaskWidth<2||result.styleMaskHeight!=1))
            throw std::runtime_error("diffuseRamp requires a horizontal single-row image");
    } else {
        result.styleMaskWidth = 2;
        result.styleMaskHeight = 2;
        result.styleMaskPixels = {
            0, 0, 0, 255, 0, 0, 0, 255,
            0, 0, 0, 255, 0, 0, 0, 255,
        };
    }
    if (matcapImage >= 0) {
        constexpr std::array<double, 4> kNoFactor{1.0, 1.0, 1.0, 1.0};
        result.matcapPixels = decodeImageRgba(
            model,
            matcapImage,
            kNoFactor,
            result.matcapWidth,
            result.matcapHeight,result.faceSdf.schemaVersion!=2&&!result.projectedHairRamp.present&&!result.specularRamp.present,authored,&result.authoredMipLevels[5]);
        if(result.projectedHairRamp.present&&(result.matcapWidth<2||result.matcapHeight<2))
            throw std::invalid_argument("projectedRamp requires a two-dimensional ramp image");
        if(result.specularRamp.present&&(result.matcapWidth<2||result.matcapHeight<2))
            throw std::invalid_argument("specularRamp requires a two-dimensional ramp image");
    } else {
        result.matcapWidth = 2;
        result.matcapHeight = 2;
        result.matcapPixels = {
            0, 0, 0, 255, 0, 0, 0, 255,
            0, 0, 0, 255, 0, 0, 0, 255,
        };
    }
    if(unlitCoverageImage>=0) {
        result.shadowColorLutPixels=decodeImageRgba(model,unlitCoverageImage,{1,1,1,1},
            result.shadowColorLutWidth,result.shadowColorLutHeight,true,authored,&result.authoredMipLevels[8]);
    }
    if (hairDataImage >= 0) {
        constexpr std::array<double, 4> kNoFactor{1.0, 1.0, 1.0, 1.0};
        result.hairDataPixels = decodeImageRgba(
            model,
            hairDataImage,
            kNoFactor,
            result.hairDataWidth,
            result.hairDataHeight,false,authored,&result.authoredMipLevels[6]);
        if(positiveHairNormalY)for(std::size_t i=0;i<result.hairDataPixels.size();i+=4) {
            result.hairDataPixels[i+1]=static_cast<std::uint8_t>(255-result.hairDataPixels[i+1]);
            result.hairDataPixels[i+3]=static_cast<std::uint8_t>(255-result.hairDataPixels[i+3]);
        }
    } else {
        result.hairDataWidth = 2;
        result.hairDataHeight = 2;
        result.hairDataPixels = {
            128, 128, 128, 128, 128, 128, 128, 128,
            128, 128, 128, 128, 128, 128, 128, 128,
        };
    }
    if (faceSdfImage >= 0) {
        constexpr std::array<double, 4> kNoFactor{1.0, 1.0, 1.0, 1.0};
        result.faceSdf.pixels = decodeImageRgba(
            model,
            faceSdfImage,
            kNoFactor,
            result.faceSdf.width,
            result.faceSdf.height,false,authored,&result.authoredMipLevels[7]);
        const std::size_t distanceChannel =
            static_cast<std::size_t>(result.faceSdf.channel);
        const std::size_t maskChannel =
            static_cast<std::size_t>(result.faceSdf.maskChannel);
        for (std::size_t pixel = 0; result.faceSdf.schemaVersion==1 &&
             pixel < result.faceSdf.pixels.size();
             pixel += 4) {
            std::uint8_t distance =
                result.faceSdf.pixels[pixel + distanceChannel];
            if (!result.faceSdf.shadowOnLowValues) {
                distance = static_cast<std::uint8_t>(255U - distance);
            }
            if (result.faceSdf.mirrorHorizontal) {
                distance = static_cast<std::uint8_t>(255U - distance);
            }
            const std::uint8_t mask =
                result.faceSdf.pixels[pixel + maskChannel];
            result.faceSdf.pixels[pixel] = distance;
            result.faceSdf.pixels[pixel + 1] = distance;
            result.faceSdf.pixels[pixel + 2] = distance;
            result.faceSdf.pixels[pixel + 3] = mask;
        }
    }
    if(projectedHairParameterImage>=0) {
        constexpr std::array<double,4> noFactor{1,1,1,1};auto& hair=result.projectedHairRamp;
        hair.parameterPixels=decodeImageRgba(model,projectedHairParameterImage,noFactor,
            hair.parameterWidth,hair.parameterHeight,false,authored,&result.authoredMipLevels[7]);
        if(hair.line.present){
            const auto& profile=material->extras.Get("azureRenderMaterial").Get("hair").Get("projectedRamp").Get("line");
            const auto texture=profile.Get("texture").Get<int>();auto& line=hair.line;
            projectedHairLineImage=model.textures.at(texture).source;
            line.pixels=decodeImageRgba(model,projectedHairLineImage,noFactor,
                line.width,line.height,false,authored,&result.authoredMipLevels[8]);
        }
    }
    if(material && material->extras.Has("azureRenderMaterial")) {
        const auto& profile=material->extras.Get("azureRenderMaterial");
        if(profile.Has("shadowColorLut")) {
            const auto& lut=profile.Get("shadowColorLut");
            if(!lut.IsObject())throw std::invalid_argument("shadowColorLut requires an object");
            for(const auto& field:lut.Get<tinygltf::Value::Object>())
                if(field.first!="schemaVersion"&&field.first!="texture"&&field.first!="flipV")
                    throw std::invalid_argument("Unknown shadowColorLut field: "+field.first);
            if(!lut.Has("schemaVersion")||!lut.Get("schemaVersion").IsNumber()||lut.Get("schemaVersion").GetNumberAsDouble()!=1)
                throw std::invalid_argument("Unsupported shadowColorLut schemaVersion");
            const double index=lut.Has("texture")&&lut.Get("texture").IsNumber()?lut.Get("texture").GetNumberAsDouble():-1;
            if(!std::isfinite(index)||std::floor(index)!=index||index<0||index>=model.textures.size())
                throw std::invalid_argument("Invalid shadowColorLut.texture");
            if(lut.Has("flipV")&&!lut.Get("flipV").IsBool())throw std::invalid_argument("shadowColorLut.flipV requires a boolean");
            shadowColorLutImage=model.textures.at(static_cast<std::size_t>(index)).source;
            result.shadowColorLutPixels=decodeImageRgba(model,shadowColorLutImage,
                {1,1,1,1},result.shadowColorLutWidth,result.shadowColorLutHeight,true,authored,nullptr);
            azurerender::validateShadowColorLutDimensions(result.shadowColorLutWidth,result.shadowColorLutHeight);
            if(result.shadowColorLutPixels.size()!=static_cast<std::size_t>(result.shadowColorLutWidth)*result.shadowColorLutHeight*4)
                throw std::invalid_argument("shadowColorLut requires exactly one image level");
            if(lut.Has("flipV")&&lut.Get("flipV").Get<bool>()) {
                const auto stride=static_cast<std::size_t>(result.shadowColorLutWidth)*4;
                for(std::uint32_t y=0;y<result.shadowColorLutHeight/2;++y)
                    std::swap_ranges(result.shadowColorLutPixels.begin()+y*stride,result.shadowColorLutPixels.begin()+(y+1)*stride,
                        result.shadowColorLutPixels.begin()+(result.shadowColorLutHeight-1-y)*stride);
            }
            result.materialFeatures|=MaterialFeatureShadowColorLut;
        }
    }
    if(material && !material->extras_json_string.empty()) {
        const auto authoredProfile=nlohmann::json::parse(material->extras_json_string);
        if(authoredProfile.contains("azureRenderMaterial")&&authoredProfile["azureRenderMaterial"].is_object()
            &&authoredProfile["azureRenderMaterial"].contains("specularInput")) {
            const auto& parent=authoredProfile["azureRenderMaterial"];
            const auto& input=parent["specularInput"];
            if(!input.is_object()||input.size()!=3||!input.contains("schemaVersion")
                ||!input.contains("source")||!input.contains("scale")
                ||!input["schemaVersion"].is_number_integer()||input["schemaVersion"]!=1
                ||!input["source"].is_string()
                ||(input["source"]!="emissive-alpha"&&input["source"]!="metallic-roughness-alpha")
                ||!input["scale"].is_number()||!std::isfinite(input["scale"].get<double>())
                ||input["scale"].get<double>()<0||input["scale"].get<double>()>1)
                throw std::invalid_argument("Invalid specularInput contract");
            if(!parent.contains("schemaVersion")||!parent["schemaVersion"].is_number_integer()
                ||parent["schemaVersion"]!=2
                ||(result.materialClass!=AssetMaterialClass::Generic&&result.materialClass!=AssetMaterialClass::Fabric
                    &&result.materialClass!=AssetMaterialClass::Metal)
                ||result.projectedHairRamp.present||result.eyeSurface.present||result.faceSdf.present
                ||(result.materialFeatures&(MaterialFeatureUnlitSurface|MaterialFeatureSceneRefraction|MaterialFeatureMultiplyComposite))
                ||result.transmission!=0||result.thickness!=0)
                throw std::invalid_argument("Incompatible specularInput material owners");
            const bool orm=input["source"]=="metallic-roughness-alpha";
            if(orm&&metallicRoughnessImage<0)
                throw std::invalid_argument("specularInput requires a metallic roughness texture");
            result.specularInput={true,orm?AssetMaterial::SpecularInput::Source::MetallicRoughnessAlpha
                :AssetMaterial::SpecularInput::Source::EmissiveAlpha,input["scale"].get<float>()};
        }
        if(authoredProfile.contains("azureRenderMaterial")&&authoredProfile["azureRenderMaterial"].is_object()
            &&authoredProfile["azureRenderMaterial"].contains("nprDiffuse")) {
            const auto& npr=authoredProfile["azureRenderMaterial"]["nprDiffuse"];
            const std::set<std::string> fields{"schemaVersion","shadowScale","lightingInputs","shadowMask","baseAo"};
            if(!npr.is_object())throw std::invalid_argument("nprDiffuse requires an object");
            for(const auto& field:fields)if(!npr.contains(field))throw std::invalid_argument("nprDiffuse requires all versioned fields");
            for(const auto& field:npr.items())if(!fields.count(field.key())&&field.key()!="indirectNormal"&&field.key()!="lighting"
                &&field.key()!="rimResponse"&&field.key()!="viewTint"&&field.key()!="mainRamp"
                &&field.key()!="characterVisibility"&&field.key()!="localDiffuseFloorScale"&&field.key()!="localDiffuseNormal"
                &&field.key()!="lightingNormal"&&field.key()!="transparentHighlights"
                &&field.key()!="rimOrigin"&&field.key()!="shadowAlbedo"&&field.key()!="rampComposition"
                &&field.key()!="shadowSaturation"&&field.key()!="mainBrightnessSaturation"&&field.key()!="sceneBands")
                throw std::invalid_argument("Unknown nprDiffuse field");
            if(!npr["schemaVersion"].is_number_integer()||npr["schemaVersion"]!=1
                ||!npr["shadowScale"].is_number()||!std::isfinite(npr["shadowScale"].get<double>())
                ||npr["shadowScale"].get<double>()<0||npr["shadowScale"].get<double>()>64
                ||npr["lightingInputs"]!="host-scene-radiance"
                ||(npr["shadowMask"]!="none"&&npr["shadowMask"]!="style-mask-gb"&&npr["shadowMask"]!="one")
                ||(npr["baseAo"]!="one"&&npr["baseAo"]!="albedo-alpha"&&npr["baseAo"]!="metallic-roughness-red"))
                throw std::invalid_argument("Invalid nprDiffuse input contract");
            if(npr.contains("shadowAlbedo")&&(!npr.at("shadowAlbedo").is_string()
                ||(npr.at("shadowAlbedo")!="lookup"&&npr.at("shadowAlbedo")!="base-color")))
                throw std::invalid_argument("Invalid nprDiffuse.shadowAlbedo");
            const bool baseShadow=npr.contains("shadowAlbedo")&&npr.at("shadowAlbedo")=="base-color";
            if(npr.contains("indirectNormal")&&(!npr["indirectNormal"].is_string()
                ||(npr["indirectNormal"]!="surface"&&npr["indirectNormal"]!="world-horizontal"
                    &&npr["indirectNormal"]!="face-frame-radial-horizontal")))
                throw std::invalid_argument("Invalid nprDiffuse indirect normal mode");
            const auto indirectNormal=npr.value("indirectNormal",std::string("surface"));
            if(indirectNormal=="face-frame-radial-horizontal"&&(result.materialClass!=AssetMaterialClass::Face
                ||!result.faceSdf.present||result.faceSdf.schemaVersion!=2))
                throw std::invalid_argument("Face-frame radial indirect normal requires a version 2 face SDF material");
            const auto& parentVersion=authoredProfile["azureRenderMaterial"]["schemaVersion"];
            if(!parentVersion.is_number_integer()||parentVersion!=2
                ||(baseShadow?bool(result.materialFeatures&MaterialFeatureShadowColorLut):!(result.materialFeatures&MaterialFeatureShadowColorLut))
                ||result.projectedHairRamp.present||result.eyeSurface.present
                ||(result.materialFeatures&(MaterialFeatureUnlitSurface|MaterialFeatureSceneRefraction|MaterialFeatureMultiplyComposite))
                ||result.transmission!=0||result.thickness!=0
                ||result.materialClass==AssetMaterialClass::Hair||result.materialClass==AssetMaterialClass::Eye
                ||result.materialClass==AssetMaterialClass::Overlay||result.materialClass==AssetMaterialClass::Emissive
                ||result.materialClass==AssetMaterialClass::Showcase
                ||((result.materialFeatures&MaterialFeatureDiffuseRamp)&&npr["shadowMask"]=="style-mask-gb"))
                throw std::invalid_argument("Incompatible nprDiffuse material owners");
            result.nprDiffuse={true,npr["shadowScale"].get<float>(),
                npr["shadowMask"]=="one"?AssetMaterial::NprDiffuse::ShadowMask::One
                    :npr["shadowMask"]=="style-mask-gb"?AssetMaterial::NprDiffuse::ShadowMask::StyleMaskGb
                    :AssetMaterial::NprDiffuse::ShadowMask::None,
                npr["baseAo"]=="metallic-roughness-red"?AssetMaterial::NprDiffuse::BaseAo::MetallicRoughnessRed
                    :npr["baseAo"]=="albedo-alpha"?AssetMaterial::NprDiffuse::BaseAo::AlbedoAlpha:AssetMaterial::NprDiffuse::BaseAo::One,
                indirectNormal=="face-frame-radial-horizontal"?AssetMaterial::NprDiffuse::IndirectNormal::FaceFrameRadialHorizontal
                    :indirectNormal=="world-horizontal"?AssetMaterial::NprDiffuse::IndirectNormal::WorldHorizontal
                    :AssetMaterial::NprDiffuse::IndirectNormal::Surface};
            if(npr.contains("rampComposition")) {
                const auto& policy=npr.at("rampComposition");
                if(!policy.is_string()||(policy!="mask-visibility"&&policy!="view-ramp-alpha"&&policy!="view-facing-mask"))
                    throw std::invalid_argument("Invalid nprDiffuse.rampComposition policy");
                result.nprDiffuse.rampComposition=policy=="view-ramp-alpha"
                    ?azurerender::NprRampComposition::ViewRampAlpha:policy=="view-facing-mask"
                        ?azurerender::NprRampComposition::ViewFacingMask:azurerender::NprRampComposition::MaskVisibility;
            }
            azurerender::validateNprRampComposition(result.nprDiffuse.rampComposition,true,result.materialProfileVersion,
                (result.materialFeatures&MaterialFeatureDiffuseRamp)!=0);
            if(npr.contains("shadowSaturation")) {
                const auto& value=npr.at("shadowSaturation");
                if(!value.is_number()||!std::isfinite(value.get<double>())||value.get<double>()<0||value.get<double>()>4)
                    throw std::invalid_argument("Invalid nprDiffuse.shadowSaturation");
                result.nprDiffuse.shadowSaturation=value.get<float>();
            }
            if(npr.contains("mainBrightnessSaturation")) {
                const auto& value=npr.at("mainBrightnessSaturation");
                if(!value.is_boolean())throw std::invalid_argument("Invalid nprDiffuse.mainBrightnessSaturation");
                result.nprDiffuse.mainBrightnessSaturation=value.get<bool>();
            }
            if(npr.contains("sceneBands")) {
                const auto& bands=npr.at("sceneBands");
                if(!bands.is_object()||bands.size()!=5||bands.value("schemaVersion",0)!=1)
                    throw std::invalid_argument("Invalid nprDiffuse.sceneBands contract");
                const auto readNumber=[&](const char* key,float limit) {
                    if(!bands.contains(key)||!bands.at(key).is_number())
                        throw std::invalid_argument("nprDiffuse.sceneBands requires numeric factors");
                    const auto value=bands.at(key).get<double>();
                    if(!std::isfinite(value)||value<0||value>limit)
                        throw std::invalid_argument("nprDiffuse.sceneBands factor outside its range");
                    return static_cast<float>(value);
                };
                result.nprDiffuse.sceneBands={readNumber("minimum",16),readNumber("maximum",16),
                    readNumber("unlitMix",1),readNumber("additionalWeight",1)};
                const auto& bounds=result.nprDiffuse.sceneBands;
                if(bounds.maximum<=0||bounds.minimum>bounds.maximum)
                    throw std::invalid_argument("Invalid nprDiffuse.sceneBands light range");
            }
            if(npr.contains("characterVisibility")) {
                result.nprDiffuse.characterVisibility=parseCharacterVisibility(
                    npr.at("characterVisibility"),"nprDiffuse.characterVisibility");
            }
            if(npr.contains("localDiffuseFloorScale")) {
                const auto& value=npr.at("localDiffuseFloorScale");
                if(!value.is_number()||!std::isfinite(value.get<double>())||value.get<double>()<0||value.get<double>()>4)
                    throw std::invalid_argument("Invalid nprDiffuse.localDiffuseFloorScale");
                result.nprDiffuse.localDiffuseFloorScale=value.get<float>();
            }
            if(npr.contains("localDiffuseNormal")) {
                const auto& value=npr.at("localDiffuseNormal");
                if(value!="surface"&&value!="indirect")
                    throw std::invalid_argument("Invalid nprDiffuse.localDiffuseNormal");
                result.nprDiffuse.localDiffuseIndirectNormal=value=="indirect";
            }
            if(npr.contains("lightingNormal")) {
                const auto& mode=npr.at("lightingNormal");
                if(!mode.is_string()||(mode!="surface"&&mode!="origin-radial-horizontal"&&mode!="screen-surface"))
                    throw std::invalid_argument("Invalid nprDiffuse.lightingNormal");
                result.nprDiffuse.radialLightingNormal=mode=="origin-radial-horizontal";
                result.nprDiffuse.screenLightingNormal=mode=="screen-surface";
            }
            if(npr.contains("transparentHighlights")) {
                const auto& value=npr.at("transparentHighlights");
                if(!value.is_boolean())throw std::invalid_argument("Invalid nprDiffuse.transparentHighlights");
                result.nprDiffuse.transparentHighlights=value.get<bool>();
            }
            if(npr.contains("rimOrigin")) {
                const auto& raw=npr.at("rimOrigin");
                if(!raw.is_object()||raw.size()!=2||!raw.contains("schemaVersion")
                    ||!raw.at("schemaVersion").is_number_integer()||raw.at("schemaVersion")!=1
                    ||!raw.contains("node")||!raw.at("node").is_string()||raw.at("node").get<std::string>().empty())
                    throw std::invalid_argument("Invalid nprDiffuse.rimOrigin contract");
                if(result.materialClass!=AssetMaterialClass::Generic&&result.materialClass!=AssetMaterialClass::Skin
                    &&result.materialClass!=AssetMaterialClass::Fabric&&result.materialClass!=AssetMaterialClass::Metal)
                    throw std::invalid_argument("nprDiffuse.rimOrigin requires a generic, skin, fabric or metal surface");
                auto& origin=result.nprDiffuse.rimOrigin;
                origin.nodeName=raw.at("node").get<std::string>();
                unsigned matches=0;
                for(std::size_t index=0;index<model.nodes.size();++index)
                    if(model.nodes[index].name==origin.nodeName){origin.node=static_cast<std::uint32_t>(index);++matches;}
                if(matches!=1)throw std::invalid_argument("nprDiffuse.rimOrigin requires one unique named node");
                origin.present=true;
            }
            if(npr.contains("lighting")) {
                const auto& raw=npr.at("lighting");
                if(!raw.is_object()||raw.size()!=3||!raw.contains("schemaVersion")
                    ||!raw.at("schemaVersion").is_number_integer()||raw.at("schemaVersion")!=1
                    ||!raw.contains("ambientColor")||!raw.contains("mainColor"))
                    throw std::invalid_argument("Invalid nprDiffuse.lighting fields or version");
                auto& lighting=result.nprDiffuse.lighting;
                for(const auto* field:{"ambientColor","mainColor"}) {
                    const auto& value=raw.at(field);
                    if(!value.is_array()||value.size()!=3)throw std::invalid_argument("Invalid nprDiffuse.lighting color");
                    auto& color=std::string(field)=="ambientColor"?lighting.ambientColor:lighting.mainColor;
                    for(unsigned i=0;i<3;++i) {
                        if(!value[i].is_number()||!std::isfinite(value[i].get<double>())||value[i].get<double>()<0||value[i].get<double>()>64)
                            throw std::invalid_argument("Invalid nprDiffuse.lighting color component");
                        color[i]=value[i].get<float>();
                    }
                }
                lighting.present=true;
            }
            if(npr.contains("rimResponse")) {
                const auto& mode=npr.at("rimResponse");
                if(!mode.is_string()||(mode!="screen-depth"&&mode!="view-facing"&&mode!="face-masked"))
                    throw std::invalid_argument("Invalid nprDiffuse.rimResponse");
                const auto& owner=authoredProfile["azureRenderMaterial"];
                // tinygltf can omit empty extra arrays; retain explicit ownership rejection.
                if(mode=="face-masked"&&owner.contains("features")
                    &&std::find(owner["features"].begin(),owner["features"].end(),"face-sdf-eligible")==owner["features"].end())
                    throw std::invalid_argument("nprDiffuse.rimResponse face-masked requires face-sdf-eligible ownership");
                result.nprDiffuse.rimResponse=mode=="face-masked"?AssetMaterial::NprDiffuse::RimResponse::FaceMasked
                    :mode=="view-facing"?AssetMaterial::NprDiffuse::RimResponse::ViewFacing
                    :AssetMaterial::NprDiffuse::RimResponse::ScreenDepth;
            }
            if(npr.contains("viewTint")) {
                const auto& raw=npr.at("viewTint");
                const bool masked=raw.is_object()&&raw.contains("mode")&&raw.at("mode")=="face-mask";
                if(!raw.is_object()||raw.size()!=(masked?5:3)||!raw.contains("schemaVersion")||!raw.at("schemaVersion").is_number_integer()
                    ||raw.at("schemaVersion")!=1||!raw.contains("scale")||!raw.at("scale").is_number()
                    ||!std::isfinite(raw.at("scale").get<double>())||raw.at("scale").get<double>()<0||raw.at("scale").get<double>()>64
                    ||!raw.contains("color")||!raw.at("color").is_array()||raw.at("color").size()!=3)
                    throw std::invalid_argument("Invalid nprDiffuse.viewTint fields or scale");
                auto& tint=result.nprDiffuse.viewTint;
                tint.scale=raw.at("scale").get<float>();
                if(masked) {
                    if(!raw.contains("geometryScale")||!raw.at("geometryScale").is_number())
                        throw std::invalid_argument("Invalid nprDiffuse.viewTint.geometryScale");
                    const double value=raw.at("geometryScale").get<double>();
                    if(!std::isfinite(value)||value<0||value>1)
                        throw std::invalid_argument("Invalid nprDiffuse.viewTint.geometryScale");
                    tint.faceMask=true;
                    tint.geometryScale=static_cast<float>(value);
                }
                for(unsigned i=0;i<3;++i) {
                    const auto& value=raw.at("color").at(i);
                    if(!value.is_number()||!std::isfinite(value.get<double>())||value.get<double>()<0||value.get<double>()>64)
                        throw std::invalid_argument("Invalid nprDiffuse.viewTint color");
                    tint.color[i]=value.get<float>();
                }
                tint.present=true;
            }
            if(npr.contains("mainRamp")) {
                const auto& raw=npr.at("mainRamp");
                if(!raw.is_object()||raw.size()!=2||!raw.contains("schemaVersion")||!raw.at("schemaVersion").is_number_integer()
                    ||raw.at("schemaVersion")!=1||!raw.contains("bias")||!raw.at("bias").is_number()
                    ||!std::isfinite(raw.at("bias").get<double>())||raw.at("bias").get<double>()<-1||raw.at("bias").get<double>()>1)
                    throw std::invalid_argument("Invalid nprDiffuse.mainRamp fields or bias");
                if((result.materialFeatures&MaterialFeatureDiffuseRamp)==0)
                    throw std::invalid_argument("nprDiffuse.mainRamp requires diffuseRamp");
                result.nprDiffuse.mainRamp={true,raw.at("bias").get<float>()};
            }
            result.materialFeatures|=MaterialFeatureNprDiffuse;
        }
    }
    int images[]={baseColorImage,normalImage,metallicRoughnessImage,specularEmissiveImage,
        styleMaskImage,matcapImage,hairDataImage,
        projectedHairParameterImage>=0?projectedHairParameterImage:faceSdfImage,
        unlitCoverageImage>=0?unlitCoverageImage:projectedHairLineImage>=0?projectedHairLineImage:shadowColorLutImage};
    if (result.stylizedToon) decodeToonMaps(model, result, images, authored);
    if(material&&!result.unlitTextureLayers.present) {
        std::array<int, 9> textures{material->pbrMetallicRoughness.baseColorTexture.index,material->normalTexture.index,
            independentCoverageTexture>=0?independentCoverageTexture:material->pbrMetallicRoughness.metallicRoughnessTexture.index,
            material->emissiveTexture.index,material->occlusionTexture.index};
        if (result.stylizedToon) {
            const auto& maps = result.stylizedToon->textures;
            for (std::size_t i = 0; i < maps.size(); ++i)
                if (maps[i] >= 0) textures[azurerender::StylizedToon::firstSlot + i] = maps[i];
        }
        const bool materialSamplers = result.stylizedToon || result.environmentUnlit ||
            result.materialClass == AssetMaterialClass::Generic || result.materialClass == AssetMaterialClass::Emissive;
        for(std::size_t slot=0;slot<(result.stylizedToon ? textures.size() : 5U);++slot) {
            if (!materialSamplers && !(slot == 2 && result.coverageTexture.present)) continue;
            if(slot==4&&((result.materialFeatures&(MaterialFeatureDiffuseRamp|MaterialFeatureDualFaceSdf|MaterialFeatureSceneRefraction))
                ||result.eyeSurface.present))continue;
            if(textures[slot]<0)continue;
            const auto& texture=model.textures.at(static_cast<std::size_t>(textures[slot]));
            if(texture.source!=images[slot])continue;
            if(texture.sampler== -1)continue;
            if(texture.sampler< -1||static_cast<std::size_t>(texture.sampler)>=model.samplers.size())
                throw std::invalid_argument(result.name+" invalid glTF sampler reference");
            const auto& sampler=model.samplers[static_cast<std::size_t>(texture.sampler)];
            auto& settings=result.textureSettings[slot];
            using Settings=azurerender::TextureImportSettings;
            switch(sampler.minFilter) {
            case -1:break;
            case 9728:case 9729:
                settings.filter=sampler.minFilter==9728?"nearest":"linear";
                settings.mipPolicy="none";settings.mipFilter=Settings::MipFilter::Nearest;break;
            case 9984:case 9985:case 9986:case 9987:
                settings.filter=(sampler.minFilter==9984||sampler.minFilter==9986)?"nearest":"linear";
                settings.mipPolicy="generate";
                settings.mipFilter=sampler.minFilter>=9986?Settings::MipFilter::Linear:Settings::MipFilter::Nearest;break;
            default:throw std::invalid_argument(result.name+" unsupported glTF minFilter");
            }
            switch(sampler.magFilter) {
            case -1:break;
            case 9728:settings.magFilter=Settings::MagFilter::Nearest;break;
            case 9729:settings.magFilter=Settings::MagFilter::Linear;break;
            default:throw std::invalid_argument(result.name+" unsupported glTF magFilter");
            }
            const auto wrap=[&](int value)->std::string {
                switch(value) {
                case 10497:return "repeat";
                case 33071:return "clamp";
                case 33648:return "mirror";
                default:throw std::invalid_argument(result.name+" unsupported glTF wrap mode");
                }
            };
            settings.wrapU=wrap(sampler.wrapS);settings.wrapV=wrap(sampler.wrapT);
        }
    }
    if(imageSettings) {
        for(std::size_t slot=0;slot<9;++slot) {
            if(images[slot]<0)continue;
            const auto& raw=imageSettings->at(static_cast<std::size_t>(images[slot]));
            if(raw.is_null())continue;
            const auto defaults=result.textureSettings[slot];
            auto settings=azurerender::TextureImportSettings::parse(raw,defaults);
            const bool layer=result.unlitTextureLayers.present&&(slot==0||(slot==4&&result.unlitTextureLayers.layerCount==2)
                ||(slot==8&&result.unlitTextureLayers.coverageLayer.present)
                ||(slot==3&&result.unlitTextureLayers.baseUvDistortion.present));
            const bool magChanged=settings.sampler(1,1).effectiveMagFilter()!=defaults.sampler(1,1).effectiveMagFilter();
            if(layer&&(settings.filter!=defaults.filter||magChanged||settings.wrapU!=defaults.wrapU||settings.wrapV!=defaults.wrapV
                ||settings.mipPolicy!=defaults.mipPolicy||settings.mipFilter!=defaults.mipFilter
                ||settings.anisotropy!=defaults.anisotropy))
                throw std::invalid_argument(result.name+" unlit layer sampler ownership violated");
            const bool lookup=(slot==4&&((result.materialFeatures&MaterialFeatureDiffuseRamp)
                ||(result.materialFeatures&MaterialFeatureDualFaceSdf)||result.eyeSurface.present))
                ||(slot==5&&(result.projectedHairRamp.present||result.specularRamp.present
                    ||(result.materialFeatures&MaterialFeatureDualFaceSdf)||(result.eyeSurface.present&&!result.eyeSurface.nprLighting)))
                ||(slot==8&&shadowColorLutImage>=0);
            const bool typed=result.stylizedToon||lookup||slot==6||slot==7||(slot==8&&!result.unlitTextureLayers.coverageLayer.present)
                ||(slot==3&&result.faceSdf.highlight.present)
                ||(slot==2&&result.coverageTexture.present);
            if(typed&&settings.colorSpace!=defaults.colorSpace)
                throw std::invalid_argument(result.name+" typed texture color space violated at slot "+std::to_string(slot));
            if(lookup&&(settings.filter!=defaults.filter||magChanged||settings.wrapU!=defaults.wrapU
                ||settings.wrapV!=defaults.wrapV||settings.mipPolicy!=defaults.mipPolicy
                ||settings.anisotropy!=defaults.anisotropy||settings.mipBias!=defaults.mipBias
                ||(slot==4&&result.faceSdf.authoredMaskMip&&settings.mipFilter!=defaults.mipFilter)
                ||(slot==5&&result.specularRamp.present&&settings.mipFilter!=defaults.mipFilter)))
                throw std::invalid_argument(result.name+
                    (slot==4&&result.faceSdf.authoredMaskMip?" invalid faceSdf.maskSampling sampler settings":
                        " fixed lookup sampler violated at slot "+std::to_string(slot)));
            result.textureSettings[slot]=std::move(settings);
        }
    }
    // Filtering XY data as RGB normals would normalize the unrelated blue channel.
    if (result.normalXYDeadZone) {
        if (result.textureSettings[1].colorSpace != "linear")
            throw std::invalid_argument("azureNormalXY requires a linear normal texture");
        result.textureSettings[1].usage = "linear";
    }
    azurerender::validateMaterialRadianceScale(result.radianceScale,
        (result.materialFeatures&MaterialFeatureMultiplyComposite)!=0);
    azurerender::validateMaterialDisplayTransform(result.displayTransform,
        (result.materialFeatures&MaterialFeatureMultiplyComposite)!=0
        ||(result.unlitTextureLayers.present&&result.unlitTextureLayers.composite==azurerender::UnlitTextureLayers::Composite::Additive));
    const bool lit=(result.materialFeatures&(MaterialFeatureUnlitSurface|MaterialFeatureMultiplyComposite|MaterialFeatureOverlay))==0
        &&!result.unlitTextureLayers.present&&result.materialClass!=AssetMaterialClass::Overlay;
    const bool microfacetClass=(result.materialClass==AssetMaterialClass::Generic||result.materialClass==AssetMaterialClass::Fabric
        ||result.materialClass==AssetMaterialClass::Metal);
    const bool ordinary=microfacetClass&&!result.nprDiffuse.present&&!result.projectedHairRamp.present&&!result.eyeSurface.present;
    azurerender::validateMaterialLighting(result.environmentLighting,result.mainLightShadow,result.materialProfileVersion,lit,ordinary,microfacetClass);
    azurerender::validateMaterialColorAdjustment(result);
    azurerender::validateMaterialNprDetail(result);
    validateMaterialCoverage(result);
    validateHairPointMipReferenceNormal(result);
    if (result.referenceDepthStencil != AssetMaterial::ReferenceDepthStencil::Ordinary
        && (result.alphaMode == AssetAlphaMode::Blend || result.materialClass == AssetMaterialClass::Overlay))
        throw std::invalid_argument(result.name + ": referenceDepthStencil requires a reference depth surface");
    azurerender::validateMaterialBlendDepth(result);
    azurerender::validateMaterialOutputPrecision(result);
    azurerender::validateMaterialUvPolicy(result);
    validateProjectedHairPrimaryTextureFootprint(result);
    validateProjectedHairReferenceRasterGrid(result);
    azurerender::validateMaterialRimResponse(result);
    validateLightmapMaterial(result);
    return result;
}

bool decodeGltfImage(tinygltf::Image* image,int imageIndex,std::string* error,std::string* warning,
    int requestedWidth,int requestedHeight,const unsigned char* bytes,int size,void* userData) {
    try {
        if(size<=0||size>64*1024*1024)throw std::invalid_argument("glTF image exceeds the source budget");
        auto* state=static_cast<azurerender::gltf::ImageImportState*>(userData);
        if(state && state->batch.collect(imageIndex,requestedWidth,requestedHeight,bytes,static_cast<std::size_t>(size)))
            return true;
        auto decoded=state && state->cache ? state->cache->decode({bytes,bytes+size})
                                            : azurerender::decodeImageBytes({bytes,bytes+size});
        if((requestedWidth>0&&decoded.width!=static_cast<unsigned>(requestedWidth))||
           (requestedHeight>0&&decoded.height!=static_cast<unsigned>(requestedHeight)))throw std::invalid_argument("glTF image dimensions differ from the declaration");
        if(state&&!decoded.mipLevels.empty())state->authored[imageIndex]={std::move(decoded.mipLevels),std::move(decoded.sourceCompression)};
        auto material=azurerender::convertImageToRgba8(std::move(decoded));
        image->width=static_cast<int>(decoded.width);image->height=static_cast<int>(decoded.height);
        image->component=4;
        if(decoded.precision==azurerender::ImagePrecision::UInt8) {
            image->bits=8;image->pixel_type=TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE;image->image=std::move(material.pixels);
        }else if(decoded.precision==azurerender::ImagePrecision::UInt16) {
            image->bits=16;image->pixel_type=TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT;image->image.resize(decoded.rgba16.size()*2);
            std::memcpy(image->image.data(),decoded.rgba16.data(),image->image.size());
        }else {
            image->bits=32;image->pixel_type=TINYGLTF_COMPONENT_TYPE_FLOAT;image->image.resize(decoded.rgba32.size()*4);
            std::memcpy(image->image.data(),decoded.rgba32.data(),image->image.size());
        }
        if(warning)for(const auto& loss:material.losses)*warning+="Image "+image->name+": "+loss+"\n";
        return true;
    }catch(const std::exception& e){if(error)*error+=e.what();return false;}
}
} // namespace

const char* assetMaterialClassName(const AssetMaterialClass value) {
    switch (value) {
        case AssetMaterialClass::Generic: return "generic";
        case AssetMaterialClass::Skin: return "skin";
        case AssetMaterialClass::Face: return "face";
        case AssetMaterialClass::Hair: return "hair";
        case AssetMaterialClass::Fabric: return "fabric";
        case AssetMaterialClass::Metal: return "metal";
        case AssetMaterialClass::Eye: return "eye";
        case AssetMaterialClass::Overlay: return "overlay";
        case AssetMaterialClass::Emissive: return "emissive";
        case AssetMaterialClass::Showcase: return "showcase";
        case AssetMaterialClass::Environment: return "environment";
    }
    return "generic";
}

void validateLightmapInputs(const LoadedAsset& asset) {
    for (const auto& material : asset.materials) validateLightmapMaterial(material);
    for (const auto& primitive : asset.primitives) {
        const auto& material = asset.materials.at(primitive.materialIndex);
        if (!material.lightmap) continue;
        if (!primitive.hasTexcoord1 || asset.texcoord1.size() != asset.vertices.size())
            throw std::invalid_argument(material.name + " azureLightmap requires TEXCOORD_1");
        const auto& transform = material.lightmap->scaleOffset;
        for (std::size_t i = 0; i < primitive.indexCount; ++i) {
            const auto index = asset.indices.at(static_cast<std::size_t>(primitive.firstIndex) + i);
            const auto& uv = asset.texcoord1.at(index);
            for (int axis = 0; axis < 2; ++axis) {
                const float value = uv[axis] * transform[axis] + transform[axis + 2];
                if (!(value >= 0 && value <= 1))
                    throw std::invalid_argument(material.name + " azureLightmap UV is outside the atlas");
            }
            if (asset.vertices.at(index).browMask != 0)
                throw std::invalid_argument(material.name + " azureLightmap conflicts with a brow mask");
        }
    }
}

void validateOutlineMaterialInputs(const LoadedAsset& asset) {
    if(!asset.texcoord1.empty()&&asset.texcoord1.size()!=asset.vertices.size())
        throw std::invalid_argument("TEXCOORD_1 stream must match the vertex table");
    for(const auto& primitive:asset.primitives) {
        const auto& material=asset.materials.at(primitive.materialIndex);
        if(!material.outlineSurface.present
            ||material.outlineSurface.normalSource==AssetMaterial::OutlineSurface::NormalSource::Geometry)continue;
        if(!primitive.hasTexcoord1||asset.texcoord1.empty())
            throw std::invalid_argument(material.name+" outlineSurface.normalSource requires TEXCOORD_1");
        for(std::size_t i=0;i<primitive.indexCount;++i) {
            const auto vertex=asset.indices.at(static_cast<std::size_t>(primitive.firstIndex)+i);
            for(float value:asset.texcoord1.at(vertex))if(!std::isfinite(value)||value< -1||value>1)
                throw std::invalid_argument(material.name+" outlineSurface.normalSource requires signed unit TEXCOORD_1 values");
        }
    }
}
AssetImage loadAssetImage(const std::string& path){
    auto image=azurerender::decodeImageFile(std::filesystem::u8path(path));
    auto converted=azurerender::convertImageToRgba8(std::move(image));
    AssetImage result;result.width=image.width;result.height=image.height;
    result.pixels=std::move(converted.pixels);result.losses=std::move(converted.losses);result.mipLevels=std::move(image.mipLevels);result.sourceCompression=std::move(image.sourceCompression);return result;
}

namespace azurerender::gltf {

void MaterialImport::attach(tinygltf::TinyGLTF& loader, GltfSceneImageCache* cache) {
    images_.cache = cache;
    loader.SetImageLoader(decodeGltfImage, &images_);
}

void MaterialImport::completeImages(tinygltf::Model& model, std::string& warnings) {
    auto& batch = images_.batch;
    if (!batch.size()) return;
    struct Result { AuthoredImageMips mips; std::string warning; };
    std::vector<Result> results(batch.size());
    batch.complete([&](std::size_t i, const GltfImageBatch::Request& task) {
        // Each slot has a distinct index and private decoder state.
        ImageImportState local;
        local.cache = images_.cache;
        std::string error;
        auto& image = model.images.at(static_cast<std::size_t>(task.index));
        if (!decodeGltfImage(&image, task.index, &error, &results[i].warning, task.width,
                             task.height, task.bytes.data(), static_cast<int>(task.bytes.size()), &local))
            throw std::runtime_error("Unable to load glTF asset: " + error);
        results[i].mips = std::move(local.authored);
    });
    for (auto& result : results) {
        images_.authored.merge(result.mips);
        warnings += result.warning;
    }
}

void MaterialImport::observe(const unsigned char* data, std::size_t size, bool binary) {
    authoredAlpha_ = readAuthoredMaterialAlpha(data, size, binary);
}

void MaterialImport::validateSource(const tinygltf::Model& model) const {
    validateEyeAuthoredAlpha(model, authoredAlpha_);
}

std::uint32_t MaterialImport::append(const tinygltf::Model& model, LoadedAsset& asset,
                                     const std::vector<nlohmann::json>* imageSettings) const {
    asset.materials.reserve(model.materials.size() + 1);
    for (const auto& material : model.materials) {
        asset.materials.push_back(loadMaterial(model, &material,&images_.authored,imageSettings));
    }
    const AssetFaceSdfProfile* faceFrame=nullptr;
    for(const auto& material:asset.materials)if(material.faceSdf.present) {
        if(faceFrame && (faceFrame->schemaVersion==2 || material.faceSdf.schemaVersion==2)
            && (faceFrame->schemaVersion!=material.faceSdf.schemaVersion || faceFrame->headNode!=material.faceSdf.headNode
                ||faceFrame->headBasis!=material.faceSdf.headBasis))
            throw std::runtime_error("A mesh resource requires a consistent dual face SDF frame");
        faceFrame=&material.faceSdf;
    }
    const std::uint32_t fallbackMaterial =
        static_cast<std::uint32_t>(asset.materials.size());
    asset.materials.push_back(loadMaterial(model, nullptr,&images_.authored));
    return fallbackMaterial;
}

std::vector<AssetMaterial> MaterialImport::read(const tinygltf::Model& model,
                                               const std::vector<nlohmann::json>& imageSettings) const {
    if (!imageSettings.empty() && imageSettings.size() != model.images.size())
        throw std::invalid_argument("Image import settings must match the glTF image table");
    std::vector<AssetMaterial> materials;
    materials.reserve(model.materials.size());
    for (const auto& source : model.materials) {
        auto material = loadMaterial(model, &source, &images_.authored, imageSettings.empty() ? nullptr : &imageSettings);
        validateEyeTextureSettings(material);
        materials.push_back(std::move(material));
    }
    return materials;
}

void validateTextures(const LoadedAsset& asset) {
    for (const auto& material : asset.materials) validateEyeTextureSettings(material);
}

unsigned surfaceUvSet(const tinygltf::Model& model,int materialIndex) {
    if(materialIndex<0)return 0;
    const auto& material=model.materials.at(static_cast<std::size_t>(materialIndex));
    int selected=-1;
    const auto include=[&](const auto& texture) {
        if(texture.index<0)return;
        if(texture.texCoord<0||texture.texCoord>1)
            throw std::runtime_error("Surface textures require TEXCOORD_0 or TEXCOORD_1");
        if(texture.extensions.count("KHR_texture_transform"))
            throw std::runtime_error("Surface texture transforms require a baked surface UV domain");
        if(selected>=0&&selected!=texture.texCoord)
            throw std::runtime_error("Mixed surface UV sets require mesh material baking");
        selected=texture.texCoord;
    };
    include(material.pbrMetallicRoughness.baseColorTexture);
    include(material.pbrMetallicRoughness.metallicRoughnessTexture);
    include(material.normalTexture);include(material.emissiveTexture);include(material.occlusionTexture);
    return selected<0?0U:static_cast<unsigned>(selected);
}

} // namespace azurerender::gltf
