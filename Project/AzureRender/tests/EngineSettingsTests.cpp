#include "scenes/BlackholeSettings.hpp"
#include "app/SceneSamplingSettings.hpp"
#include "app/PlayerDisplayPreferences.hpp"
#include "runtime/EngineSettings.hpp"
#include "render/MainLightShadowSettings.hpp"
#include "render/RenderQuality.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/SceneDocument.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "runtime/ComponentRegistry.hpp"
#include <chrono>
#include "foundation/FramePacing.hpp"
#include <cmath>
#include <limits>
#include <iostream>
using namespace azurerender;
void check(bool v,const char* m){if(!v)throw std::runtime_error(m);}
void checkSceneSampling() {
    SettingRegistry registry;
    registerEngineSettings(registry);
    using Request = game::SceneSampling;
    ecs::World world;
    RenderSettings authored;
    const auto scale = [&] {
        return resolveSceneSamplingSettings(&registry, authored, &world).scalePercent;
    };
    check(scale() == 100 && !world.findComponentArray<Request>(), "Absent sampling stays allocation-free");
    const auto first = world.createEntity();
    const auto second = world.createEntity();
    world.addComponent(first, Request{});
    check(scale() == 100, "Default scene scale");
    auto& request = *world.tryGet<Request>(first);
    for (const auto percent : {35U, 50U, 75U, 100U}) {
        request.scalePercent = percent;
        check(scale() == percent, "Active scale request");
    }
    authored.scalePercent = 90;
    for (const auto invalid : {0U, 34U, 101U, (std::numeric_limits<std::uint32_t>::max)()}) {
        request.scalePercent = invalid;
        check(scale() == 90, "Out-of-range requests leave authored scale intact");
    }
    request.scalePercent = 35;
    world.addComponent(second, Request{75});
    check(scale() == 90, "Ambiguous requests leave authored scale intact");
    world.removeComponent<Request>(first);
    check(scale() == 75, "Remaining request after dense storage compaction");
    check(resolveSceneSamplingSettings(nullptr, authored, &world).scalePercent == 75, "No registry");
    check(resolveSceneSamplingSettings(&registry, authored, nullptr).scalePercent == 90, "No active world");
    const auto allocated = scale();
    world.tryGet<Request>(second)->scalePercent = 50;
    check(resolveAllocatedRenderSettings(&registry, authored, allocated).scalePercent == 75 &&
          scale() == 50, "Recompute at the next frame boundary");
    registry.start();
    for (const auto source : {SettingSource::DefaultFile, SettingSource::UserFile, SettingSource::Project,
                              SettingSource::CommandLine, SettingSource::Console}) {
        check(registry.set("render.scalePercent", 100, source).passed, "Explicit scale layer");
        registry.applyPending();
        check(scale() == 100, "Explicit native scale takes precedence over the scene");
        check(registry.reset("render.scalePercent", source).passed, "Release explicit scale layer");
        registry.applyPending();
        check(scale() == 50, "Restored scene scale");
    }
    world.destroyEntity(second);
    check(scale() == 90 && authored.scalePercent == 90, "Removal restores authoring");
}
void checkRenderQuality() {
    {
        SettingRegistry registry;
        registerEngineSettings(registry);
        check(registry.get("render.bloomPyramidLevels") == 0, "Local bloom retained by default");
        check(registry.get("render.bloomReconstruction") == 0 && registry.get("render.bloomResolution") == 1 &&
              !registry.set("render.bloomReconstruction", 3, SettingSource::Project).passed &&
              !registry.set("render.bloomReconstruction", 1.5, SettingSource::Project).passed &&
              !registry.set("render.bloomResolution", 0, SettingSource::Project).passed &&
              !registry.set("render.bloomResolution", 11, SettingSource::Project).passed,
              "Progressive bloom is opt-in with bounded resolution");
        check(!registry.set("render.bloomPyramidLevels", 2.5, SettingSource::Project).passed &&
              !registry.set("render.bloomPyramidLevels", 7, SettingSource::Project).passed &&
              !registry.set("render.bloomPyramidLevels", -1, SettingSource::Project).passed &&
              !registry.set("render.bloomBudgetMiB", 0, SettingSource::Project).passed &&
              !registry.set("render.bloomBudgetMiB", 513, SettingSource::Project).passed &&
              !registry.set("render.bloomSpread", 1.001, SettingSource::Project).passed, "Validate bloom settings");
        check(registry.set("render.bloomPyramidLevels", 5, SettingSource::Project).passed &&
              registry.set("render.bloomSpread", 0.7, SettingSource::CommandLine).passed,
              "Independent bloom request");
        registry.start();
        check(!registry.set("render.bloomPyramidLevels", 2, SettingSource::Console).passed &&
              registry.get("render.bloomPyramidLevels") == 5, "Keep the allocated pyramid until restart");
    }
    for (int tier = -1; tier <= 2; ++tier) {
        SettingRegistry registry;
        registerEngineSettings(registry);
        for (auto invalid : {SettingRegistry::Json(-2), SettingRegistry::Json(3), SettingRegistry::Json(true),
                             SettingRegistry::Json(1.0), SettingRegistry::Json("high")})
            check(!registry.set(kRenderQualityTier, invalid, SettingSource::Project).passed, "Typed tier range");
        check(registry.set(kRenderQualityTier, tier, SettingSource::Project).passed, "Select render tier");
        registry.start();
        check(!registry.set(kRenderQualityTier, 0, SettingSource::Console).passed, "Tier is startup only");
        for (auto type : {SceneType::Sample, SceneType::Character}) {
            RenderSettings authored;
            authored.sceneType = type;
            authored.antiAliasing = 0;
            authored.scalePercent = 73;
            const auto active = resolveRenderSettings(registry, authored);
            check(active.antiAliasing == (tier < 0 ? 0U : tier == 0 ? 1U : 4U), "Renderer-independent AA request");
            check(active.scalePercent == 73 && registry.get("runtime.vsync") == true,
                  "Selection preserves independent scale and window controls");
        }
        check(registry.get("render.msaaSamples") == (tier < 0 || tier == 2 ? 4 : 2),
              "MSAA request is separate from active AA mode");
        check(registry.get("render.multisampleStencil") == (tier >= 0), "Authored stencil compatibility");
        check(registry.get("render.msaaSharedLighting") == false, "Full sample shading by default");
        check(registry.get("render.reuseMsaaAttachments") == false, "Snapshot storage is independent by default");
        check(registry.get("render.reuseScalePipelines") == false, "Scale changes retain the legacy path by default");
        check(registry.get("render.msaaEdgeFilter") == false, "Edge filtering after MSAA is opt-in");
        check(registry.get("render.compactObjectShadows") == (tier == 0 || tier == 1),
              "Compact shadow atlas tracks low and balanced presets");
        const auto shadow = mainLightShadowLayout(registry);
        check(shadow.filter == MainLightShadowFilter::ContactHardening, "Preserve authored soft shadows");
        check(shadow.atlasSize == (tier == 0 ? 0U : tier == 1 ? 2048U : 4096U),
              "Main light reads the same startup choice as the render overlay");
    }
    SettingRegistry registry;
    registerEngineSettings(registry);
    check(registry.set(kRenderQualityTier, 0, SettingSource::UserFile).passed, "Low user profile");
    check(registry.set(kRenderQualityTier, 2, SettingSource::Project).passed, "Higher priority selection");
    check(registry.set("render.msaaSamples", 2, SettingSource::CommandLine).passed, "Select 2x with high shadows");
    check(registry.set(MainLightShadowLayout::filterKey, 5, SettingSource::Project).passed, "Select a fixed kernel");
    check(registry.set(MainLightShadowLayout::filterKey, 1, SettingSource::CommandLine).passed,
          "Allow a cheaper kernel with unchanged shadow resolution");
    check(registry.set("render.msaaSharedLighting", true, SettingSource::Project).passed, "Opt into shared lighting");
    check(registry.set("render.msaaEdgeFilter", true, SettingSource::Project).passed, "Enable post-resolve filter");
    check(!registry.set("render.msaaEdgeFilter", 1, SettingSource::CommandLine).passed, "Require boolean edge filter");
    check(registry.set("render.compactObjectShadows", true, SettingSource::Project).passed, "Use compact atlas");
    check(registry.set("render.reuseMsaaAttachments", true, SettingSource::Project).passed, "Enable sample reuse");
    check(!registry.set("render.reuseMsaaAttachments", 2, SettingSource::CommandLine).passed, "Reject numeric reuse");
    check(registry.set("render.reuseScalePipelines", true, SettingSource::Project).passed,
          "A project can preserve compatible pipelines on resize");
    check(!registry.set("render.reuseScalePipelines", 1, SettingSource::CommandLine).passed, "Reject numeric resize policy");
    check(!registry.set("render.compactObjectShadows", 1, SettingSource::CommandLine).passed, "Atlas type");
    check(!registry.set("render.msaaSharedLighting", 1, SettingSource::CommandLine).passed, "Require a boolean");
    check(registry.set("render.scalePercent", 87, SettingSource::Project).passed, "Independent scale");
    registry.applyPending();
    check(registry.get("render.reuseScalePipelines") == true, "Invalid override preserves the project choice");
    auto report = renderQualityReport(registry, 4, 1, 0, "unsupported");
    check(report.at("tier") == 2 && report.at("source") == "project" &&
          report.at("settings").at("render.msaaSamples").at("inherited") == false &&
          report.at("settings").at("render.msaaSharedLighting").at("value") == true &&
          report.at("settings").at("render.compactObjectShadows").at("value") == true &&
          report.at("settings").at("render.compactObjectShadows").at("inherited") == false &&
          report.at("settings").at("render.reuseMsaaAttachments").at("value") == true &&
          report.at("settings").at("render.reuseMsaaAttachments").at("inherited") == false &&
          report.at("settings").at("render.msaaSharedLighting").at("inherited") == false &&
          report.at("settings").at(MainLightShadowLayout::key).at("inherited") == true &&
          report.at("settings").at(MainLightShadowLayout::filterKey).at("value") == 1 &&
          report.at("settings").at(MainLightShadowLayout::filterKey).at("inherited") == false &&
          report.at("requestedSamples") == 2 && report.at("actualSamples") == 1 &&
          report.at("fallback") == "unsupported", "Requested and actual samples stay distinguishable");
    const auto shared = report.at("sharedLighting");
    check(shared.at("requested") == true && shared.at("eligible") == false &&
          shared.at("reason") == "no-multisampling", "Single-sample fallback cannot share lighting");
    check(renderQualityReport(registry, 4, 2, 1024, "").at("sharedLighting").at("eligible") == true,
          "Balanced samples permit shared lighting");
    const auto limited = renderQualityReport(registry, 4, 4, 1024, "", false).at("sharedLighting");
    check(limited.at("available") == false && limited.at("eligible") == false &&
          limited.at("reason") == "catalog-limit", "Retain sample shading for a saturated catalog");
    check(registry.reset("render.msaaSamples", SettingSource::CommandLine).passed, "Release sample override");
    registry.applyPending();
    check(registry.get("render.msaaSamples") == 4, "High defaults restored");
    check(registry.set("render.antiAliasing", 0, SettingSource::DefaultFile).passed, "Explicit AA opt-out");
    registry.start();
    check(!registry.set("render.compactObjectShadows", false, SettingSource::Console).passed, "Atlas is startup only");
    check(!registry.set("render.reuseMsaaAttachments", false, SettingSource::Console).passed &&
          registry.get("render.reuseMsaaAttachments") == true, "Keep ownership stable while the frame is active");
    check(registry.get("render.compactObjectShadows") == true, "Rejected live changes retain compact atlas");
    check(!registry.set("render.msaaSharedLighting", false, SettingSource::Console).passed, "Shading is startup only");
    check(resolveRenderSettings(registry, {}).msaaEdgeFilter, "Edge filter follows its project option");
    check(registry.set("render.msaaEdgeFilter", false, SettingSource::Console).passed, "Live edge filter override");
    registry.applyPending();
    check(!resolveRenderSettings(registry, {}).msaaEdgeFilter, "Live option reaches the effective view");
    check(registry.reset("render.msaaEdgeFilter", SettingSource::Console).passed, "Restore project option");
    registry.applyPending();
    check(resolveRenderSettings(registry, {}).msaaEdgeFilter, "Restored filtering without reallocating samples");
    check(registry.get("render.msaaSharedLighting") == true, "Rejected live changes retain shared lighting");
    const auto active = resolveRenderSettings(registry, {});
    check(active.antiAliasing == 0 && active.scalePercent == 87 && mainLightShadowLayout(registry).atlasSize == 4096,
          "An explicit field remains authoritative with independent defaults");
    check(renderQualityReport(registry, active.antiAliasing, 1, 0, "").at("requestedSamples") == 1,
          "Disabled MSAA requests single sampling");
}
void checkSavedQuality() {
    using Json = nlohmann::json;
    ProjectSaveStore profile;
    for (const auto& payload : {Json(nullptr), Json::array({2,1}), Json::array({1,3}),
             Json::array({1,-2}), Json::array({1,true}), Json::array({1,1.0}),
             Json::array({1,2147483648ULL}), Json::array({1,18446744073709551615ULL}),
             Json::array({1,0,2})}) {
        profile.write("render-quality", payload);
        SettingRegistry registry;
        registerEngineSettings(registry);
        check(!applyPlayerQualityPreference(registry, profile), "Ignore unknown or malformed quality choices");
        registry.start();
        check(registry.get(kRenderQualityTier) == -1 && profile.read("render-quality") == payload,
              "Preserve startup defaults and stored bytes");
    }
    for (int tier = -1; tier <= 2; ++tier) {
        profile.write("render-quality", Json::array({1, tier}));
        SettingRegistry registry;
        registerEngineSettings(registry);
        check(applyPlayerQualityPreference(registry, profile), "Read a current profile");
        registry.start();
        check(registry.source(kRenderQualityTier) == SettingSource::UserFile &&
              registry.get(kRenderQualityTier) == tier, "Load a tier before allocating resources");
    }
    SettingRegistry overlay;
    registerEngineSettings(overlay);
    check(applyPlayerQualityPreference(overlay, profile), "Reopen saved profile");
    check(overlay.set(kRenderQualityTier, 0, SettingSource::Project).passed, "Apply project priority");
    check(overlay.set(kRenderQualityTier, 1, SettingSource::CommandLine).passed, "Apply command-line priority");
    overlay.start();
    check(overlay.get(kRenderQualityTier) == 1 && overlay.get("render.msaaSamples") == 2,
          "Preserve explicit overrides");
}
int main(){try{
    checkSavedQuality();
    checkRenderQuality();
    checkSceneSampling();
    {
        SettingRegistry settings;
        registerEngineSettings(settings);
        check(settings.get("render.spatialUpscaling") == true, "FSR startup default");
        check(settings.set("render.spatialUpscaling", false, SettingSource::CommandLine).passed,
              "Linear display startup override");
        settings.applyPending();
        check(settings.get("render.spatialUpscaling") == false, "Linear display selection");
        RenderSettings authored;
        setBlackholeSettings(authored.sceneSettings, {BlackholeQuality::Balanced, BlackholeCamera::Close});
        check(!settings.set("render.blackholeQuality",3,SettingSource::Console).passed, "Invalid scene quality");
        check(settings.set("render.blackholeQuality",0,SettingSource::Console).passed, "Legacy quality overlay");
        settings.applyPending();
        RenderSettingOverlay layer;
        layer.apply(settings,authored);
        const auto overridden = blackholeSettings(authored.sceneSettings);
        check(overridden.quality==BlackholeQuality::Performance && overridden.camera==BlackholeCamera::Close,
            "Quality override must preserve the scene camera");
        check(settings.reset("render.blackholeQuality",SettingSource::Console).passed,"Reset scene quality");
        settings.applyPending();
        layer.apply(settings,authored);
        check(blackholeSettings(authored.sceneSettings).quality==BlackholeQuality::Balanced,
            "Reset must restore the authored quality");
        const auto legacy = blackholeSettings(migrateRenderSettings(authored,4).sceneSettings);
        check(legacy.quality==BlackholeQuality::Cinematic && legacy.camera==BlackholeCamera::Front,"Version 4 defaults");
        check(blackholeSettings(migrateRenderSettings(authored,5).sceneSettings).camera==BlackholeCamera::Close,
            "Version 5 preserves the authored scene options");
    }
    RenderSettings styled;
    decodeLevelRenderSettings(styled,{{"nprLighting",{{"schemaVersion",1},{"enabled",true},
        {"ambientColor",{1.2,.9,.8}},{"ambientDirection",{0,1,0}},{"directionBias",.15},
        {"directionGain",1.5},{"directionFloor",.5},{"outdoorGain",1.05},{"shadowAmbientGain",.8},{"ambientWeight",.2877224684},
        {"indoorMix",0},{"litAmbientMix",1},{"mainColorMix",1},{"shadowOverride",1},{"specularFloor",.55},{"useSceneIrradiance",false}}}});
    const auto styledJson=encodeLevelRenderSettings(styled);
    check(styledJson.contains("nprLighting")&&styledJson.at("nprLighting").at("enabled")==true,
        "NPR illumination must roundtrip through the shared scene settings contract");
    check(std::abs(styledJson.at("nprLighting").at("specularFloor").get<float>()-.55F)<1e-7F,
        "Scene-owned specular floors must roundtrip independently from shadow visibility");
    check(std::abs(styledJson.at("nprLighting").at("ambientWeight").get<float>()-.2877224684F)<1e-7F,
        "Global ambient weight must roundtrip independently from material and screen occlusion");
    for(const auto& mutation:{nlohmann::json{{"schemaVersion",1.5}},nlohmann::json{{"enabled",1}},
        nlohmann::json{{"directionGain",true}},nlohmann::json{{"ambientWeight",-1}},nlohmann::json{{"ambientWeight",true}},nlohmann::json{{"ambientDirection",{0,0,0}}},
        nlohmann::json{{"ambientColor",{1,2}}},nlohmann::json{{"mainColorMix",-1}},nlohmann::json{{"specularFloor",-.1}},
        nlohmann::json{{"specularFloor",1.1}},nlohmann::json{{"specularFloor",true}},nlohmann::json{{"unknown",1}}}){
        auto invalid=styledJson;invalid["nprLighting"].update(mutation);bool rejected=false;
        try{RenderSettings value;decodeLevelRenderSettings(value,invalid);}catch(const std::exception&){rejected=true;}
        check(rejected,"Malformed NPR illumination must be rejected");
    }
    auto styleScene=SceneDocument::fromAsset("test.gltf");styleScene.renderSettings=styled;
    const auto styleFile=std::filesystem::temp_directory_path()/("azure-npr-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".azscene");
    styleScene.save(styleFile);auto styleReopened=SceneDocument::load(styleFile);std::filesystem::remove(styleFile);
    check(encodeNprLighting(styleReopened.renderSettings.nprLighting)==styledJson.at("nprLighting"),"Standalone scene must preserve NPR illumination");
    check(!migrateRenderSettings(styled,16).nprLighting.enabled,"Earlier settings versions retain their compatible NPR mode");
    RenderSettings lutDefaults;
    const auto lutJson=encodeLevelRenderSettings(lutDefaults);
    check(lutJson.contains("gradeLut")&&lutJson.at("gradeLut").at("asset")=="",
        "Color grading LUT configuration must persist through the public level settings contract");
    RenderSettings tracing;
    decodeLevelRenderSettings(tracing,{{"renderer","pathtracing"},{"pathTraceSamples",64},{"pathTraceBounces",6}});
    const auto savedTracing=encodeLevelRenderSettings(tracing);
    check(savedTracing.contains("renderer")&&savedTracing.at("renderer")=="pathtracing","Path tracing mode persists through scene settings");
    RenderSettings sky;
    decodeLevelRenderSettings(sky,{{"skyMode",2},{"skyColor",{.1F,.2F,.3F}},{"skyIntensity",1.5F},{"skyRotation",90.F}});
    const auto savedSky=encodeLevelRenderSettings(sky);
    check(savedSky.contains("skyMode")&&savedSky.at("skyMode")==2,"Sky mode persists through scene settings");
    check(savedSky.at("skyColor")==nlohmann::json({.1F,.2F,.3F}),"Solid sky color persists");
    for(const auto& invalid:{nlohmann::json{{"skyMode",3}},nlohmann::json{{"skyIntensity",-1}},nlohmann::json{{"skyColor",{1,2}}}}){
        bool rejected=false;try{decodeLevelRenderSettings(sky,invalid);}catch(const std::exception&){rejected=true;}
        check(rejected&&encodeLevelRenderSettings(sky)==savedSky,"Invalid sky edit is rejected atomically");
    }
    auto skyScene=SceneDocument::fromAsset("test.gltf");skyScene.renderSettings=sky;
    const auto skyFile=std::filesystem::temp_directory_path()/("azure-sky-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".azscene");
    skyScene.save(skyFile);const auto reopenedSky=SceneDocument::load(skyFile);std::filesystem::remove(skyFile);
    check(reopenedSky.renderSettings.sky.mode==sky.sky.mode&&reopenedSky.renderSettings.sky.color==sky.sky.color,"Standalone scene sky survives save and reopen");
    SettingRegistry registry;registerEngineSettings(registry);RenderSettings render;render.grade.exposureEv=1.5F;
    check(!registry.describe().at("render.features.face-sdf").value("editorVisible",true),"Extension controls are code-owned rather than generic editor settings");
    check(registry.describe().at("render.exposure").value("editorVisible",false),"General rendering controls remain available");
    RenderSettings basic;basic.sceneType=SceneType::Sample;
    check(!resolveRenderSettings(registry,basic).faceSdf.enabled,"Generic scenes must not activate character face shading by default");
    check(!resolveRenderSettings(registry,basic).characterPresentation.platformEnabled,"Generic scenes must not generate showcase platforms");
    check(resolveRenderSettings(registry,render).faceSdf.enabled,"Legacy character scenes retain their declared face behavior");
    check(registry.set("render.features.face-sdf",false,SettingSource::Project).passed,"Project can disable a render feature");registry.applyPending();
    check(!resolveRenderSettings(registry,render).faceSdf.enabled,"Explicit project disable wins over legacy selection");
    check(!registry.set("render.features.unknown",true,SettingSource::Project).passed,"Unknown features produce a typed settings diagnostic");
    constexpr auto refresh = "developer.levelAutoRefresh";
    check(registry.get(refresh)==false,"Player level polling is opt-in");
    check(!registry.set(refresh,1,SettingSource::CommandLine).passed,"Level polling takes a boolean");
    check(registry.set(refresh,true,SettingSource::CommandLine).passed,"Development runs can opt into level polling");
    check(registry.get("runtime.vsync")==true,"Default synchronized presentation is explicit");
    check(registry.set("runtime.vsync",false,SettingSource::CommandLine).passed,"Startup presentation override");
    registry.applyPending();check(registry.get("runtime.vsync")==false,"Startup override reaches the shared setting");
    check(!registry.set("runtime.vsync",1,SettingSource::Console).passed,"Presentation setting requires a boolean");
    check(registry.get("runtime.windowMode")==0 && registry.get("runtime.windowResolution")==3
        && registry.get("runtime.alwaysOnTop")==false,"Default window preferences preserve the supplied client size");
    check(registry.replaceLayer({{"runtime.windowMode",1},{"runtime.windowResolution",2},{"runtime.alwaysOnTop",true}},
        SettingSource::UserFile).passed,"Window preferences accept the original modes and presets");
    check(!registry.set("runtime.windowMode",2,SettingSource::Console).passed,"Unknown window mode is rejected");
    check(!registry.set("runtime.windowResolution",4,SettingSource::Console).passed,"Unknown window preset is rejected");
    check(!registry.set("runtime.alwaysOnTop",1,SettingSource::Console).passed,"Topmost requires a boolean");
    registry.applyPending();
    check(registry.get("runtime.windowMode")==1 && registry.get("runtime.windowResolution")==2
        && registry.get("runtime.alwaysOnTop")==true,"User window preferences reach the startup settings");
    registry.start();
    check(registry.get(refresh)==true && registry.source(refresh)==SettingSource::CommandLine,
          "Level polling uses the resolved startup value");
    check(!registry.set(refresh,false,SettingSource::Console).passed,"Level polling requires a new player session");
    check(!registry.set("runtime.windowResolution",0,SettingSource::Console).passed,"Startup window presets require a new host session");
    check(!registry.set("runtime.vsync",true,SettingSource::Console).passed,"Presentation changes require a new host session");
    check(registry.set("runtime.maxFrameRate",100,SettingSource::Console).passed,"Frame rate is a shared runtime setting");
    registry.applyPending();
    check(std::abs(framePacingWaitSeconds(.005,registry.get("runtime.maxFrameRate").get<unsigned>())-.005)<1e-12,"Wait only for the remaining frame budget");
    check(framePacingWaitSeconds(.02,60)==0,"Slow frames are never delayed or caught up by skipping work");
    check(framePacingWaitSeconds(.005,0)==0,"Unlimited mode has no pacing wait");
    check(std::abs(framePacingWaitSeconds(0,60)-1.0/60)<1e-12,"An empty frame uses its complete time budget");
    check(!registry.set("runtime.maxFrameRate",-1,SettingSource::Console).passed,"Negative rate is rejected");
    check(!registry.set("runtime.maxFrameRate",1001,SettingSource::Console).passed,"Out of range rate is rejected");
    check(!registry.set("runtime.maxFrameRate",60.5,SettingSource::Console).passed,"Fractional frame rates are rejected");
    check(registry.set("runtime.maxFrameRate",0,SettingSource::Console).passed,"Unlimited setting is valid");
    registry.applyPending();check(framePacingWaitSeconds(.005,registry.get("runtime.maxFrameRate").get<unsigned>())==0,"Runtime changes reach the pacing contract");
    check(registry.reset("runtime.maxFrameRate",SettingSource::Console).passed,"Frame rate can be reset");registry.applyPending();
    check(framePacingWaitSeconds(.005,registry.get("runtime.maxFrameRate").get<unsigned>())>0,"Reset restores the configured pacing policy");
    for(double elapsed:{-1.0,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}) {
        bool rejected=false;try{static_cast<void>(framePacingWaitSeconds(elapsed,60));}catch(const std::invalid_argument&){rejected=true;}
        check(rejected,"Invalid elapsed time cannot become a sleep duration");
    }
    RenderSettingOverlay overlay;overlay.apply(registry,render);
    check(render.grade.exposureEv==1.5F,"Project rendering retained without an override");
    check(registry.set("render.exposure",2.0,SettingSource::Console).passed,"Validated render override");registry.applyPending();overlay.apply(registry,render);
    check(render.grade.exposureEv==2.F,"Boundary affects production RenderSettings");
    registry.reset("render.exposure",SettingSource::Console);registry.applyPending();overlay.apply(registry,render);
    check(render.grade.exposureEv==1.5F,"Reset restores project rendering");
    check(registry.set("render.diagnosticView",4,SettingSource::CommandLine).passed,"Command setting");registry.applyPending();overlay.apply(registry,render);
    check(render.diagnosticView==4,"Typed diagnostic applies");
    RenderSettings authored;authored.grade.exposureEv=1.5F;
    registry.set("render.exposure",2.0,SettingSource::Console);registry.applyPending();
    auto effective=resolveRenderSettings(registry,authored);
    check(authored.grade.exposureEv==1.5F&&effective.grade.exposureEv==2.F,"Rendering snapshot preserves authoring state");
    registry.reset("render.exposure",SettingSource::Console);registry.applyPending();
    effective=resolveRenderSettings(registry,authored);check(effective.grade.exposureEv==1.5F,"Fresh snapshot reset uses authored value");
    check(!registry.replaceLayer({{"render.exposure",0.0},{"render.diagnosticView",5}},SettingSource::Project).passed,"Layer validates all before applying");
    registry.applyPending();check(registry.get("render.exposure")==0.0,"Failed project layer keeps defaults");
    {
        RenderSettings lens;
        check(!encodeLevelRenderSettings(lens).contains("lensDispersion"), "Lens defaults to a neutral image");
        check(!encodeLevelRenderSettings(lens).contains("sourceJitterPixels"), "Source jitter defaults to zero");
        decodeLevelRenderSettings(lens, {{"sourceJitterPixels", {-0.5F, 0.375F}}});
        decodeLevelRenderSettings(lens, {{"lensDispersion", {0.004F, -0.006F}}});
        RenderSettings lensCopy;
        decodeLevelRenderSettings(lensCopy, encodeLevelRenderSettings(lens));
        check(lensCopy.grade.lensDispersion == std::array<float, 2>{0.004F, -0.006F}, "Lens dispersion roundtrip");
        check(lensCopy.grade.sourceJitterPixels == std::array<float, 2>{-0.5F, 0.375F}, "Source jitter roundtrip");
        for (const auto& invalid : {nlohmann::json::array({0.501F, 0}), nlohmann::json::array({0, -0.501F}),
                                    nlohmann::json::array({0}), nlohmann::json::array({0, 0, 0}),
                                    nlohmann::json::array({false, 0})}) {
            bool rejected = false;
            try {
                RenderSettings bad;
                decodeLevelRenderSettings(bad, {{"sourceJitterPixels", invalid}});
            } catch (const std::invalid_argument&) { rejected = true; }
            check(rejected, "Invalid source jitter must be rejected");
        }
        for (const auto& invalid : {nlohmann::json::array({1.0F, 0.0F}), nlohmann::json::array({0, -0.051F}),
                                    nlohmann::json::array({0.0F}), nlohmann::json::array({0, 0, 0}),
                                    nlohmann::json::array({false, 0})}) {
            bool rejected = false;
            try {
                RenderSettings bad;
                decodeLevelRenderSettings(bad, {{"lensDispersion", invalid}});
            } catch (const std::invalid_argument&) { rejected = true; }
            check(rejected, "Invalid lens dispersion must be rejected");
        }
        RenderSettings graded;
        decodeLevelRenderSettings(graded,{{"gradeLift",{-0.05F,0.0F,0.04F}},{"gradeGamma",{0.95F,0.92F,1.02F}},
            {"vignetteStrength",0.35F},{"vignetteInner",0.42F},{"vignetteOuter",1.18F}});
        const auto gradedJson=encodeLevelRenderSettings(graded);
        check(gradedJson.contains("gradeLift")&&gradedJson.contains("gradeGamma")&&gradedJson.contains("vignetteStrength"),
            "Non-default lift/gamma/vignette must persist through level renderSettings");
        RenderSettings roundtripped;
        decodeLevelRenderSettings(roundtripped,gradedJson);
        check(std::abs(roundtripped.grade.vignetteStrength-0.35F)<1e-6F&&std::abs(roundtripped.grade.gamma[1]-0.92F)<1e-6F,
            "Lift/gamma/vignette roundtrip preserves authored values");
        ecs::World world;
        const auto low=world.createEntity();
        ecs::PostProcessVolumeComponent cloudy;
        cloudy.enabled=true;cloudy.priority=1;cloudy.exposureEv=-0.45F;cloudy.contrast=0.92F;
        cloudy.bloomStrength=0.55F;cloudy.vignetteStrength=0.28F;cloudy.gamma={0.97F,0.94F,1.0F};
        world.componentArray<ecs::PostProcessVolumeComponent>().insert(low,cloudy);
        const auto high=world.createEntity();
        ecs::PostProcessVolumeComponent night;
        night.enabled=false;night.priority=10;night.exposureEv=0.15F;night.saturation=1.18F;night.vignetteStrength=0.40F;
        world.componentArray<ecs::PostProcessVolumeComponent>().insert(high,night);
        RenderSettings active;
        check(ecs::applyActivePostProcessVolume(world,active)&&std::abs(active.grade.exposureEv+0.45F)<1e-6F
            &&std::abs(active.bloom.strength-0.55F)<1e-6F,"Enabled post-process volume applies to RenderSettings");
        world.componentArray<ecs::PostProcessVolumeComponent>().tryGet(high)->enabled=true;
        check(ecs::applyActivePostProcessVolume(world,active)&&std::abs(active.grade.exposureEv-0.15F)<1e-6F
            &&std::abs(active.grade.vignetteStrength-0.40F)<1e-6F,"Higher-priority enabled post-process volume overrides lower priority");
        world.componentArray<ecs::PostProcessVolumeComponent>().tryGet(low)->enabled=false;
        world.componentArray<ecs::PostProcessVolumeComponent>().tryGet(high)->enabled=false;
        RenderSettings untouched;untouched.grade.exposureEv=0.75F;
        check(!ecs::applyActivePostProcessVolume(world,untouched)&&untouched.grade.exposureEv==0.75F,
            "Disabled post-process volumes leave RenderSettings untouched");
        using Volume = ecs::PostProcessVolumeComponent;
        const auto& registry = runtimeComponentRegistry();
        const auto envelope = [](const nlohmann::json& data) {
            return nlohmann::json{{"type",Volume::kTypeId},{"version",1},{"data",data}};
        };
        auto& a = *world.tryGet<Volume>(low);
        auto& b = *world.tryGet<Volume>(high);
        a.enabled = b.enabled = true;
        a.priority = b.priority = 4;
        RenderSettings tie;
        check(ecs::applyActivePostProcessVolume(world, tie) && tie.grade.exposureEv == a.exposureEv,
              "Equal priorities preserve the lower entity ID");
        a.exposureEv = -1;
        b.exposureEv = 1;
        b.priority = 10;
        b.weight = .5F;
        b.bloomEnabled = false;
        RenderSettings mixed;
        check(ecs::applyActivePostProcessVolume(world, mixed) && mixed.grade.exposureEv == 0 &&
              mixed.bloom.enabled && std::abs(mixed.bloom.strength - .275F) < 1e-6F,
              "Higher weighted grade fades bloom energy over the base");
        check(!mixed.bloom.scatter, "A legacy volume inherits the device bloom spread");
        b.overrideWhiteBalance = b.overrideBloomShape = b.overrideLutContribution = true;
        b.whiteBalanceTemperature = -20;
        b.whiteBalanceTint = 10;
        b.bloomSoftKnee = .75F;
        b.bloomScatter = .75F;
        b.lutContribution = .25F;
        RenderSettings shaped;
        check(ecs::applyActivePostProcessVolume(world,shaped,0,.25F) &&
              shaped.grade.whiteBalance == std::array<float,2>{-10,5} && shaped.grade.lutContribution == .625F &&
              shaped.bloom.softKnee == .375F && shaped.bloom.scatter == .5F,
              "Optional grading and bloom controls interpolate from the active view");
        b.weight = 1;
        b.startSeconds = 20;
        b.periodSeconds = 24;
        b.durationSeconds = 8;
        b.fadeInSeconds = b.fadeOutSeconds = 2;
        check(ecs::postProcessWeight(b,20) == 0 && ecs::postProcessWeight(b,20.5) == .15625F &&
              ecs::postProcessWeight(b,21) == .5F && ecs::postProcessWeight(b,0) == 1 &&
              ecs::postProcessWeight(b,3) == .5F && ecs::postProcessWeight(b,4) == 0,
              "Cyclic fade crosses the clock boundary and uses smoothstep");
        RenderSettings day;
        check(ecs::applyActivePostProcessVolume(world,day,44.5) && day.grade.exposureEv == -.6875F,
              "Time seeking is independent of prior frames");
        const auto nan = std::numeric_limits<float>::quiet_NaN();
        b.weight = nan;
        check(ecs::postProcessWeight(b,0) == 0, "Non-finite weights cannot contaminate the frame");
        for (const auto& invalid : {envelope({{"weight",1.01}}), envelope({{"durationSeconds",2},{"fadeInSeconds",3}}),
                                    envelope({{"periodSeconds",4},{"startSeconds",4}}), envelope({{"fadeOutSeconds",2}}),
                                    envelope({{"shape",3}}), envelope({{"shape",1.5}}), envelope({{"center",{0,nan,0}}}),
                                    envelope({{"halfExtents",{1,0,1}}}), envelope({{"radius",0}}),
                                    envelope({{"blendDistance",-.1}})}) {
            bool rejected = false;
            try { registry.validate(Volume::kTypeId,invalid); } catch (const std::exception&) { rejected = true; }
            check(rejected, "Invalid volume timing, weight or geometry must fail reflection");
        }
        ecs::World reopened;
        const auto legacy = reopened.createEntity();
        registry.install(Volume::kTypeId,reopened,legacy,envelope({{"enabled",true},{"exposureEv",2}}));
        const auto saved = registry.encode(Volume::kTypeId,reopened,legacy);
        check(saved.at("data").at("weight") == 1 && saved.at("data").at("periodSeconds") == 0 &&
              saved.at("data").at("shape") == 0, "Existing v1 volumes stay global at full weight without a period");
        const auto overlay = reopened.createEntity();
        registry.install(Volume::kTypeId,reopened,overlay,envelope({{"enabled",true},{"weight",.25},
            {"priority",2},{"exposureEv",-2},{"durationSeconds",4},{"fadeOutSeconds",1}}));
        const auto persisted = registry.encode(Volume::kTypeId,reopened,overlay);
        registry.install(Volume::kTypeId,reopened,overlay,persisted);
        RenderSettings replay;
        check(ecs::applyActivePostProcessVolume(reopened,replay,3.5) && replay.grade.exposureEv == 1.5F,
              "Reflected timing survives encode and reopen");

        using Point = std::array<float,3>;
        ecs::World local;
        const auto boxId = local.createEntity();
        registry.install(Volume::kTypeId,local,boxId,envelope({{"enabled",true},{"priority",6},{"exposureEv",3},
            {"shape",1},{"center",{10,-2,3}},{"halfExtents",{8,9,7}},{"blendDistance",10}}));
        auto& box = *local.tryGet<Volume>(boxId);
        RenderSettings absent;
        absent.grade.exposureEv = 2;
        check(!ecs::applyActivePostProcessVolume(local,absent) &&
              !ecs::applyActivePostProcessVolume(local,absent,0,.6F,Point{10,nan,3}) && absent.grade.exposureEv == 2,
              "Missing and non-finite observers leave local-only views untouched");
        check(ecs::postProcessWeight(box,0,Point{18,7,10}) == 1 &&
              ecs::postProcessWeight(box,0,Point{21,11,10}) == .5F &&
              ecs::postProcessWeight(box,0,Point{10,-2,-11.5F}) == .15625F &&
              ecs::postProcessWeight(box,0,Point{10,-2,20}) == 0,
              "Box falloff uses smooth Euclidean distance outside faces and edges");
        // Reuse the animated grade above. At 21 s both fades are halfway at (13, 2, 3).
        registry.install(Volume::kTypeId,world,high,envelope({{"shape",2},{"center",box.center},
            {"radius",3},{"blendDistance",4},{"weight",.5}}));
        const auto& sphere = *world.tryGet<Volume>(high);
        check(ecs::postProcessWeight(sphere,0,box.center) == .5F &&
              ecs::postProcessWeight(sphere,0,Point{10,-5,3}) == .5F &&
              ecs::postProcessWeight(sphere,0,Point{10,-2,-4}) == 0,
              "Sphere keeps the authored weight through its surface and fades to zero outside");
        registry.install(Volume::kTypeId,world,world.createEntity(),registry.encode(Volume::kTypeId,local,boxId));
        RenderSettings nested;
        check(ecs::applyActivePostProcessVolume(world,nested) && nested.grade.exposureEv == -1 &&
              ecs::applyActivePostProcessVolume(world,nested,21,.25F,Point{13,2,3}) &&
              nested.grade.exposureEv == 2.75F && nested.grade.whiteBalance[0] == -2.5F &&
              nested.grade.lutContribution == .90625F && nested.bloom.scatter == .3125F,
              "Nested sphere multiplies distance, cyclic fade and weight over the reopened box");
        box.blendDistance = 0;
        check(ecs::postProcessWeight(box,0,Point{18,-2,3}) == 1 &&
              ecs::postProcessWeight(box,0,Point{18.01F,-2,3}) == 0, "Zero blend distance includes the boundary");
        box.halfExtents[0] = 0;
        check(ecs::postProcessWeight(box,0,box.center) == 0, "Invalid runtime bounds cannot become global");
        ecs::World sparse;
        const auto lower = sparse.createEntity(), upper = sparse.createEntity();
        registry.install(Volume::kTypeId, sparse, lower, envelope({{"enabled", true}, {"priority", -1}, {"saturation", .625},
            {"bloomStrength", .25}, {"overrideWhiteBalance", true}, {"whiteBalanceTint", -5}}));
        registry.install(Volume::kTypeId, sparse, upper, envelope({
            {"enabled", true}, {"channelMask", Volume::Exposure | Volume::Temperature | Volume::Curve |
                                              Volume::Dispersion | Volume::Vibrance},
            {"exposureEv", 2}, {"whiteBalanceTemperature", 30}, {"toneMode", 1}, {"vibrance", 1.42},
            {"fringeGreen", .01}, {"fringeBlue", -.01}}));
        RenderSettings isolated;
        check(ecs::applyActivePostProcessVolume(sparse, isolated) && isolated.grade.exposureEv == 2 &&
              isolated.grade.whiteBalance == std::array<float, 2>{30, -5} &&
              isolated.grade.toneCurve == ToneCurve::Neutral && isolated.grade.lensDispersion[1] == -.01F &&
              isolated.grade.saturation == .625F && isolated.grade.vibrance == 1.42F && isolated.bloom.strength == .25F,
              "A full-weight sparse overlay keeps lower unselected channels");
    }
    std::cout<<"Rendering overlay, source and reset passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
