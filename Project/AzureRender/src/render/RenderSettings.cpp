#include "RenderSettings.hpp"
#include "render/sky/SkyMaterial.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {

namespace {

struct ShowcaseLook {
    std::string name;
    GradeSettings grade;
    BloomSettings bloom;
    OutlineSettings outline;
};

std::vector<ShowcaseLook>& showcaseLooks() {
    static std::vector<ShowcaseLook> looks;
    return looks;
}

template <std::size_t Size>
std::array<float, Size> readFloatArray(
    const nlohmann::json& json,
    const char* field) {
    const auto values = json.at(field).get<std::vector<float>>();
    if (values.size() != Size) {
        throw std::runtime_error(std::string(field) + " has invalid length");
    }
    std::array<float, Size> result{};
    std::copy(values.begin(), values.end(), result.begin());
    return result;
}

}  // namespace

void loadShowcasePresetCatalog(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error("Unable to open showcase look catalog: " + path.string());
    }
    const nlohmann::json root = nlohmann::json::parse(input);
    if (root.at("schemaVersion").get<std::uint32_t>()
            != kShowcasePresetVersion) {
        throw std::runtime_error("Unsupported showcase look catalog schema");
    }
    std::vector<ShowcaseLook> loaded;
    for (const auto& item : root.at("looks")) {
        ShowcaseLook look;
        look.name = item.at("name").get<std::string>();
        const auto& grade = item.at("grade");
        look.grade.exposureEv = grade.at("exposureEv").get<float>();
        look.grade.saturation = grade.at("saturation").get<float>();
        look.grade.contrast = grade.at("contrast").get<float>();
        look.grade.tint = readFloatArray<3>(grade, "tint");
        const auto& bloom = item.at("bloom");
        look.bloom.threshold = bloom.at("threshold").get<float>();
        look.bloom.strength = bloom.at("strength").get<float>();
        const auto& outline = item.at("outline");
        look.outline.strength = outline.at("strength").get<float>();
        look.outline.color = readFloatArray<3>(outline, "color");
        loaded.push_back(std::move(look));
    }
    if (loaded.size() != 5) {
        throw std::runtime_error("Showcase look catalog must define five looks");
    }
    showcaseLooks() = std::move(loaded);
}

RenderSettings migrateRenderSettings(
    RenderSettings settings,
    const std::uint32_t sourceSchemaVersion) {
    if (sourceSchemaVersion == 0
        || sourceSchemaVersion > RenderSettings::kSchemaVersion) {
        throw std::invalid_argument("Unsupported RenderSettings schema version");
    }
    if (sourceSchemaVersion < 4) {
        settings.sceneType = SceneType::Character;
    }
    builtinSceneSettings().migrate(settings.sceneSettings, sourceSchemaVersion);
    if (sourceSchemaVersion < 6) {
        settings.characterPresentation = {};
    }
    if (sourceSchemaVersion < 7) {
        settings.shadow = {};
    }
    if (sourceSchemaVersion < 8) {
        settings.cameraNear=.1F;settings.cameraFar=100;settings.shadowDistance=100;
    }
    if (sourceSchemaVersion < 9) settings.antiAliasing = 1;
    if(sourceSchemaVersion<19&&settings.antiAliasing>3)
        throw std::invalid_argument("Multisample anti-aliasing requires RenderSettings version 19");
    if(sourceSchemaVersion<18&&settings.antiAliasing>2)
        throw std::invalid_argument("Temporal anti-aliasing requires RenderSettings version 18");
    settings.migrateFeatures(sourceSchemaVersion);
    if (sourceSchemaVersion < 15) settings.environmentSpecularModel=EnvironmentSpecularModel::LegacySchlick;
    if(sourceSchemaVersion<16)settings.screenSpaceReflection={};
    if(sourceSchemaVersion<17)settings.nprLighting={};
    validateRenderSettings(settings);
    return settings;
}

std::string_view showcasePresetName(const std::uint32_t preset) {
    const auto& looks = showcaseLooks();
    return preset < looks.size() ? std::string_view(looks[preset].name)
                                 : std::string_view("Unknown");
}

void applyShowcasePresetLook(
    RenderSettings& settings,
    const std::uint32_t preset) {
    const auto& looks = showcaseLooks();
    if (preset >= looks.size()) {
        throw std::invalid_argument("showcasePreset must be within 0 and 4");
    }

    settings.showcasePreset = preset;
    settings.stylizedLightingEnabled = true;
    settings.innerOutlineEnabled = true;
    settings.silhouetteOutlineEnabled = true;
    settings.grade.toneMappingEnabled = true;
    settings.bloom.enabled = true;

    settings.grade = looks[preset].grade;
    settings.bloom = looks[preset].bloom;
    settings.outline = looks[preset].outline;
}

void validateRenderSettings(const RenderSettings& settings) {
    if (settings.pipeline) settings.pipeline->validate();
    validateScreenSpaceReflection(settings.screenSpaceReflection);
    validateNprLighting(settings.nprLighting);
    using feature::requireRange;
    settings.validateFeatures();
    if(settings.pathTraceSamples<1||settings.pathTraceSamples>65536||settings.pathTraceBounces<1||settings.pathTraceBounces>16) throw std::invalid_argument("Path tracing requires 1..65536 samples and 1..16 bounces");
    if(environmentSpecularModelName(settings.environmentSpecularModel)=="unknown")
        throw std::invalid_argument("Unknown environment specular model");
    if (static_cast<std::uint32_t>(settings.sky.mode)>2) throw std::invalid_argument("Unknown sky mode");
    requireRange(settings.sky.intensity,0.F,32.F,"sky.intensity");
    requireRange(settings.sky.rotationDegrees,-360.F,360.F,"sky.rotationDegrees");
    const auto& world = settings.sky.world;
    requireRange(world.backgroundExposure,-8.F,8.F,"world.backgroundExposure");
    requireRange(world.backgroundBlur,0.F,1.F,"world.backgroundBlur");
    requireRange(world.backgroundOpacity,0.F,1.F,"world.backgroundOpacity");
    if (world.selected() && (world.studioLight.size() > 120 ||
        world.studioLight.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos))
        throw std::invalid_argument("Expected a studio light identifier");
    if (settings.sky.material) validateSkyMaterial(*settings.sky.material);
    for(float value:settings.sky.color)requireRange(value,0.F,1.F,"sky.color");
    builtinSceneSettings().validate(settings.sceneSettings);

    requireRange(settings.outline.silhouetteWidthPixels,0.F,8.F,"outline.silhouetteWidthPixels");
    if (settings.scalePercent < RenderSettings::kMinScalePercent ||
        settings.scalePercent > RenderSettings::kMaxScalePercent)
        throw std::invalid_argument("Scene scale must be within 35..100 percent");
    if (settings.antiAliasing > 4) throw std::invalid_argument("Unknown anti-aliasing quality");
    if (static_cast<unsigned>(settings.renderPath) > 2) throw std::invalid_argument("Unknown render path");
    requireRange(settings.localLightStrength, 0.F, 2.F, "localLightStrength");
    requireRange(settings.styleMaskStrength, 0.0F, 2.0F, "styleMaskStrength");
    requireRange(settings.cameraNear,.01F,10,"cameraNear");
    requireRange(settings.cameraFar,.01F,5000,"cameraFar");
    requireRange(settings.shadowDistance,.01F,5000,"shadowDistance");
    if (settings.cameraNear>=settings.cameraFar || settings.shadowDistance<=settings.cameraNear
        || settings.shadowDistance>settings.cameraFar)
        throw std::invalid_argument("Camera requires near < shadowDistance <= far");
    settings.shadow.validate(settings.cameraNear, settings.shadowDistance);
    requireRange(
        settings.diffuseBandThreshold,
        0.05F,
        0.95F,
        "diffuseBandThreshold");
    if (settings.showcasePreset > 4) {
        throw std::invalid_argument("showcasePreset must be within 0 and 4");
    }
    if (settings.diagnosticView > 4) {
        throw std::invalid_argument("diagnosticView must be within 0 and 4");
    }
    validateUnlitEffectFrame(settings.unlitEffects);
    requireRange(settings.outline.strength, 0.0F, 2.0F, "outline.strength");
    requireRange(
        settings.outline.depthThreshold,
        0.001F,
        2.0F,
        "outline.depthThreshold");
    requireRange(
        settings.outline.normalThreshold,
        0.001F,
        1.0F,
        "outline.normalThreshold");
    for (const float channel : settings.outline.color) {
        requireRange(channel, 0.0F, 8.0F, "outline.color channel");
    }

}

}  // namespace azurerender

#include "foundation/SettingRegistry.hpp"
#include "render/MainLightShadowSettings.hpp"
#include "render/RenderQuality.hpp"
namespace azurerender {
void registerRenderSettings(SettingRegistry& r) {
    registerMainLightShadowQuality(r);
    r.add({"render.shadowDistance","Shadow coverage distance in metres",100.0,.01,5000.,false,true,false});
    r.add({"render.scalePercent", "Scene resolution as an integer percentage of the output",
           RenderSettings::kMaxScalePercent, RenderSettings::kMinScalePercent,
           RenderSettings::kMaxScalePercent, false, true, false});
    r.add({"render.reuseScalePipelines", "Retain compatible scene pipelines on resolution scale changes",
           false, {}, {}, false, true, true});
    r.add({"render.antiAliasing","Anti-aliasing: off, edge adaptive, supersampling, temporal, multisampling",1,0.,4.,false,true,false});
    r.add({"render.msaaSamples","Requested scene samples in multisample mode (2 or 4)",4,2.,4.,false,true,true});
    r.add({"render.spatialUpscaling","Use FSR 1 for reduced-resolution scenes",true,{},{},false,true,true});
    r.add({"render.ssaaLineFilter", "Stabilize fine high-contrast lines in the primary supersampling resolve",
           false, {}, {}, false, true, true});
    r.add({"render.multisampleStencil","Allow multisampled depth-stencil attachments",false,{},{},false,true,true});
    r.add({"render.reuseMsaaAttachments", "Reuse primary color and depth for a preceding opaque snapshot",
           false, {}, {}, false, true, true});
    r.add({"render.msaaEdgeFilter", "Apply the display edge filter after multisample resolve",
           false, {}, {}, false, true, false});
    r.add({"render.bloomPyramidLevels", "HDR bloom levels, zero selects the local filter",
           0, 0., 6., false, true, true});
    r.add({"render.bloomWide", "Preserve hue and distribute bloom across the entire pyramid",
           false, {}, {}, false, true, true});
    r.add({"render.bloomBudgetMiB", "Maximum bloom image bytes in MiB across the view",
           128, 1., 512., false, true, true});
    r.add({"render.bloomSpread", "Fraction of bloom energy retained by the next coarser level",
           0.6, 0., 1., false, true, true});
    r.add({"render.compactObjectShadows", "Trim unused object and spotlight shadow atlas pages at first allocation",
           false, {}, {}, false, true, true});
    r.add({"render.msaaSharedLighting", "Share lighting across covered MSAA samples on eligible opaque materials",
           false, {}, {}, false, true, true});
    registerRenderQuality(r);
    r.add({"render.diagnosticView","Diagnostic view: beauty, normal, outline, shadow, depth",0,0.,4.,false,true,false});
    r.add({"render.exposure","Temporary exposure in EV",0.0,-8.,8.,false,true,false});
    for (const auto& option : builtinSceneSettings().options()) {
        if (!option.overlayKey.empty())
            r.add({option.overlayKey, option.description, static_cast<int>(option.defaultValue),
                0., static_cast<double>(option.choices.size() - 1), false, true, false, false});
    }
}
}
