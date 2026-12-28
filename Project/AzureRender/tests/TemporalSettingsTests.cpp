#include "render/RenderSettings.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "foundation/SettingRegistry.hpp"
#include "render/SpatialAntiAliasing.hpp"
#include "app/SceneUpscalingReport.hpp"
#include <iostream>
#include <stdexcept>
using namespace azurerender;
void checkTemporalSetting(bool value,const char* why){if(!value)throw std::runtime_error(why);}
template<class F>void rejectTemporalSetting(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}checkTemporalSetting(rejected,"Invalid temporal setting must be rejected");}
int main()try{
    checkTemporalSetting(RenderSettings::kSchemaVersion==20,"Current render settings contract must declare version 20");
    RenderSettings settings;checkTemporalSetting(settings.antiAliasing==1,"Spatial AA remains the authored default");
    for(int mode=0;mode<3;++mode)checkTemporalSetting(spatialAntiAliasingMode(mode,true)==mode,"Spatial quality modes retain their mapping");
    checkTemporalSetting(spatialAntiAliasingMode(3,true)==0&&spatialAntiAliasingMode(3,false)==1,"Temporal success and unavailable history use explicit output paths");
    for(unsigned mode=0;mode<=4;++mode){settings.antiAliasing=mode;validateRenderSettings(settings);}
    settings.antiAliasing=5;rejectTemporalSetting([&]{validateRenderSettings(settings);});settings.antiAliasing=3;
    rejectTemporalSetting([&]{(void)migrateRenderSettings(settings,17);});
    checkTemporalSetting(migrateRenderSettings(settings,18).antiAliasing==3,"Current settings version accepts temporal mode");
    const auto encoded=encodeLevelRenderSettings(settings);
    checkTemporalSetting(encoded.at("schemaVersion")==20&&encoded.at("antiAliasing")==3,"Full JSON settings declare the current version and temporal mode");
    RenderSettings roundtrip;decodeLevelRenderSettings(roundtrip,encoded);checkTemporalSetting(roundtrip.antiAliasing==3,"Temporal mode roundtrips through the shared contract");
    rejectTemporalSetting([&]{decodeLevelRenderSettings(roundtrip,{{"antiAliasing",3}});});
    rejectTemporalSetting([&]{decodeLevelRenderSettings(roundtrip,{{"schemaVersion",17},{"antiAliasing",3}});});
    for(const auto& version:{nlohmann::json(RenderSettings::kSchemaVersion+1),nlohmann::json(18.5),nlohmann::json(-1),nlohmann::json(true)})
        rejectTemporalSetting([&]{decodeLevelRenderSettings(roundtrip,{{"schemaVersion",version},{"antiAliasing",3}});});
    decodeLevelRenderSettings(roundtrip,{{"exposure",.5}});
    checkTemporalSetting(roundtrip.antiAliasing==3,"An older partial overlay can inherit the current temporal mode");
    for(unsigned mode=0;mode<3;++mode){RenderSettings legacy;decodeLevelRenderSettings(legacy,{{"antiAliasing",mode}});checkTemporalSetting(legacy.antiAliasing==mode,"Legacy mode meanings are preserved");}
    SettingRegistry registry;registerRenderSettings(registry);const auto description=registry.describe("render.antiAliasing");
    checkTemporalSetting(registry.get("render.ssaaLineFilter") == false, "SSAA line filtering is opt-in");
    checkTemporalSetting(!registry.set("render.ssaaLineFilter", 1, SettingSource::CommandLine).passed,
                         "SSAA line filtering requires a boolean");
    checkTemporalSetting(registry.set("render.ssaaLineFilter", true, SettingSource::Project).passed,
                         "SSAA line filtering accepts a project default");
    registry.applyPending();
    checkTemporalSetting(registry.get("render.ssaaLineFilter") == true, "Read SSAA option at startup");
    checkTemporalSetting(description.at("render.antiAliasing").at("maximum")==4&&description.at("render.antiAliasing").at("default")==1,
        "Console and UI metadata share the current range and existing default");
    checkTemporalSetting(registry.set("render.antiAliasing",3,SettingSource::Console).passed,"Console accepts temporal AA");
    checkTemporalSetting(!registry.set("render.antiAliasing",5,SettingSource::Console).passed,"Console rejects unknown AA modes");
    settings.antiAliasing=4;rejectTemporalSetting([&]{(void)migrateRenderSettings(settings,18);});
    checkTemporalSetting(migrateRenderSettings(settings,19).antiAliasing==4,"Version 19 accepts geometric multisampling");
    rejectTemporalSetting([&]{decodeLevelRenderSettings(roundtrip,{{"schemaVersion",18},{"antiAliasing",4}});});
    decodeLevelRenderSettings(roundtrip,encodeLevelRenderSettings(settings));checkTemporalSetting(roundtrip.antiAliasing==4,"Multisample settings roundtrip");
    decodeLevelRenderSettings(roundtrip,{{"exposure",.25}});checkTemporalSetting(roundtrip.antiAliasing==4,"Partial overlays inherit multisample quality");
    checkTemporalSetting(spatialAntiAliasingMode(4,false,true)==0&&spatialAntiAliasingMode(4,false,false)==1,"Actual sample readiness controls spatial fallback");
    for (int mode = 0; mode <= 4; ++mode) {
        for (bool temporal : {false, true}) {
            for (bool sampled : {false, true}) {
                const int normal = spatialAntiAliasingMode(mode, temporal, sampled);
                const int edge = spatialAntiAliasingMode(mode, temporal, sampled, true);
                checkTemporalSetting(edge == (mode == 4 ? 1 : normal), "Post-resolve filtering is independent of other AA modes");
            }
        }
    }
    SceneUpscalingHistory history;
    auto* pending = history.begin({883,497}, {1280,720}, 69, 1, true, false);
    pending->edgeFilter = true;
    checkTemporalSetting(sceneUpscalingReport(history).at("edgeFilterFrames") == 0, "Recording is not submission");
    history.submitted(5);
    checkTemporalSetting(sceneUpscalingReport(history).at("edgeFilterExecuted") == true, "Submitted filter");
    history.begin({1280,720}, {1280,720}, 100, 1, true, true);
    history.submitted(8);
    const auto diagnostic = sceneUpscalingReport(history);
    checkTemporalSetting(diagnostic.at("edgeFilterFrames") == 1 && diagnostic.at("edgeFilterExecuted") == false,
                         "Do not inherit edge observations from older submissions");
    auto* ssaa = history.begin({640,360},{320,180},100,2,true,false);
    ssaa->ssaaLineFilter = true;
    checkTemporalSetting(sceneUpscalingReport(history).at("ssaaLineFilterFrames") == 0,
                         "Line filter observation requires a submitted frame");
    history.submitted(9);
    const auto lines = sceneUpscalingReport(history);
    checkTemporalSetting(lines.at("ssaaLineFilterExecuted") == true && lines.at("ssaaLineFilterFrames") == 1
                         && lines.at("edgeFilterFrames") == 1, "Separate SSAA and post-resolve observations");
    history.begin({640,360},{320,180},100,2,true,true);
    history.submitted(10);
    checkTemporalSetting(sceneUpscalingReport(history).at("ssaaLineFilterExecuted") == false,
                         "Do not inherit line filtering into a diagnostic view");
    checkTemporalSetting(registry.set("render.antiAliasing",4,SettingSource::Console).passed,"Console accepts multisample mode");
    std::cout<<"Temporal settings version, migration, overlays and metadata passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
