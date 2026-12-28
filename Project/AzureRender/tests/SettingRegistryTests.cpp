// U4 red-test draft. Move into tests only after F5 commit.
#include "foundation/SettingRegistry.hpp"
#include <fstream>
#include <iostream>
#include <thread>
using namespace azurerender;
using Json=nlohmann::json;
void check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
template<class F>void rejects(F function){bool failed=false;try{function();}catch(const std::exception&){failed=true;}check(failed,"Expected rejection");}
void testPresetDefaults(const std::filesystem::path& file) {
    const auto declare = [](SettingRegistry& registry) {
        registry.add({"window.size", "Size", 100, 10, 1000, false, true, false});
        registry.add({"window.pinned", "Pinned", false, {}, {}, false, true, true});
        registry.add({"locked", "Read only", false, {}, {}, true});
    };
    const std::vector<Json> rows{
        {{"window.size", 120}, {"window.pinned", false}},
        {{"window.size", 300}, {"window.pinned", true}}};
    SettingRegistry registry;
    declare(registry);
    const auto initial = registry.descriptionSnapshot();
    for (auto invalid : std::vector<std::vector<Json>>{
            {}, {Json::object()}, {Json::array()}, {rows[0], {{"window.size", 200}}},
            {rows[0], {{"window.size", 300}, {"other", true}}}, {{{"window.size", 1}}},
            {{{"locked", false}}}, {{{"window.pinned", 1}}}, {{{"unknown", 4}}}}) {
        rejects([&] { registry.addPreset("layout", "", invalid); });
        check(registry.descriptionSnapshot() == initial, "Invalid preset must not publish partial defaults");
    }
    registry.addPreset("layout", "Layout", rows);
    rejects([&] { registry.addPreset("overlap", "", rows); });
    rejects([&] { registry.addPreset("nested", "", {{{"layout", 0}}}); });
    check(registry.source("window.size") == SettingSource::Default && registry.get("layout") == -1,
          "Opt-in presets preserve original declarations");
    check(registry.set("layout", 1, SettingSource::Project).passed, "Choose a startup layout");
    const auto pending = registry.descriptionSnapshot();
    const auto& size = pending->at("window.size");
    check(size.at("pending") == 300 && size.at("value") == 100 && size.at("pendingInherited") == true &&
          size.at("inherited") == false && size.at("preset") == "layout", "Observe before publishing");
    registry.applyPending();
    check(registry.get("window.pinned") == true && registry.source("window.size") == SettingSource::Project,
          "One selector supplies the resolved source for independent fields");
    const auto revision = registry.revision();
    check(!registry.replaceLayer({{"layout", 0}, {"window.pinned", 1}}, SettingSource::Project).passed,
          "Reject mixed layer with an invalid field");
    registry.applyPending();
    check(registry.revision() == revision && registry.get("layout") == 1, "Failed layer stays atomic");
    registry.saveLayer(file, SettingSource::Project);
    check(Json::parse(std::ifstream(file)).at("values") == Json{{"layout", 1}},
          "Derived fields must not become explicit on disk");
    SettingRegistry empty;
    declare(empty);
    empty.addPreset("layout", "Layout", rows);
    const auto beforeStart = empty.descriptionSnapshot();
    empty.start();
    check(beforeStart->at("layout").at("projectRestart") == false &&
          empty.descriptionSnapshot()->at("layout").at("projectRestart") == true,
          "Starting without a layer refreshes the project editing capability");
    SettingRegistry opened;
    declare(opened);
    opened.addPreset("layout", "Layout", rows);
    check(opened.load(file, SettingSource::Project).passed, "Load selector from project");
    opened.start();
    check(opened.get("window.size") == 300 && opened.get("window.pinned") == true,
          "Restart recovers all inherited fields");
    check(!opened.set("layout", 0, SettingSource::Console).passed &&
          !opened.reset("layout", SettingSource::Project).passed, "Startup profile remains immutable");
    check(opened.set("window.size", 100, SettingSource::Console).passed, "Override a runtime field");
    opened.applyPending();
    check(opened.get("window.size") == 100 && opened.describe().at("window.size").at("inherited") == false,
          "Explicit value equal to declaration still wins");
    check(opened.reset("window.size", SettingSource::Console).passed, "Release explicit field");
    opened.applyPending();
    check(opened.get("window.size") == 300, "Reset recovers active profile");
    const auto activeRevision = opened.revision();
    check(!opened.stageProjectRestart("window.size", 200).passed &&
          !opened.stageProjectRestart("layout", -2).passed && !opened.stageProjectRestart("layout", 1.0).passed &&
          !opened.stageProjectRestart("locked", false).passed, "Reject non-preset and invalid restart data");
    check(opened.stageProjectRestart("layout", 0).passed, "Queue selection for next project start");
    opened.applyPending();
    const auto queued = opened.descriptionSnapshot();
    check(opened.revision() == activeRevision && opened.get("layout") == 1 && opened.get("window.size") == 300 &&
          queued->at("layout").at("restartChanged") && queued->at("layout").at("restartProjectValue") == 0 &&
          queued->at("window.size").at("pending") == 120 && queued->at("window.pinned").at("pending") == false,
          "Editing a startup profile previews its defaults without resource reload");
    check(!opened.replaceLayer({{"layout", 0}}, SettingSource::Project).passed &&
          !opened.replaceLayer({{"layout", 2}}, SettingSource::Project, true).passed &&
          !opened.replaceLayer({{"layout", 0}}, SettingSource::UserFile, true).passed &&
          opened.descriptionSnapshot() == queued, "Switch errors leave queued state intact");
    check(opened.stageProjectRestart("window.pinned", true).passed, "Queue independent startup override");
    opened.saveLayer(file, SettingSource::Project);
    check(Json::parse(std::ifstream(file)).at("values") == Json{{"layout", 0}, {"window.pinned", true}},
          "Project writes queued options without serializing derived defaults");
    SettingRegistry restarted;
    declare(restarted);
    restarted.addPreset("layout", "Layout", rows);
    check(!restarted.stageProjectRestart("layout", 1).passed, "Initial load uses the normal layer API");
    check(restarted.load(file, SettingSource::Project).passed, "Reopen staged project");
    restarted.start();
    check(restarted.get("window.size") == 120 && restarted.get("window.pinned") == true,
          "Reopened profile owns the new defaults and override");
    check(restarted.stageProjectRestart("window.pinned", std::nullopt).passed, "Clear startup override");
    restarted.applyPending();
    check(restarted.get("window.pinned") == true &&
          restarted.describe().at("window.pinned").at("pending") == false, "Reset applies on next launch");
    check(restarted.replaceLayer(Json::object(), SettingSource::Project, true).passed, "Switch to an empty project");
    restarted.applyPending();
    restarted.saveLayer(file, SettingSource::Project);
    check(restarted.get("layout") == 0 && restarted.describe().at("layout").at("pending") == -1 &&
          Json::parse(std::ifstream(file)).at("values").empty(), "Project switch cannot leak previous startup values");
}

void testProjectSwitch(const std::filesystem::path& file) {
    SettingRegistry registry;
    registry.add({"runtime.workers", "Workers", 2, 1., 8., false, true, true});
    registry.add({"runtime.pause", "Pause", false, {}, {}, false, true, false});
    registry.add({"runtime.locked", "Device", 1, {}, {}, true, true, true});
    const auto project = SettingSource::Project;
    const Json first{{"runtime.workers", 4}};
    check(registry.replaceLayer(first, project).passed, "Initial project configuration");
    registry.start();
    const auto revision = registry.revision();
    check(registry.replaceLayer(first, project, true).passed, "Switch between identical startup layers");
    check(registry.replaceLayer({{"runtime.workers", 5}}, project, true).passed, "Stage independent startup setting");
    registry.applyPending();
    const auto staged = registry.descriptionSnapshot();
    check(registry.revision() == revision && registry.get("runtime.workers") == 4 &&
          staged->at("runtime.workers").at("pending") == 5, "Switch cannot resize live resources");
    check(!registry.replaceLayer({{"runtime.workers", 6}}, project).passed &&
          !registry.replaceLayer({{"runtime.workers", 6}}, SettingSource::UserFile, true).passed &&
          !registry.stageProjectRestart("runtime.workers", 6).passed &&
          !registry.set("runtime.workers", 3, project).passed, "Only a complete project switch can stage this value");
    for (const Json invalid : {Json{{"runtime.workers", 0}}, Json{{"runtime.workers", false}},
                               Json{{"runtime.workers", 3}, {"runtime.locked", 2}}})
        check(!registry.replaceLayer(invalid, project, true).passed && registry.descriptionSnapshot() == staged,
              "Invalid project configuration replaced a staged value");
    registry.saveLayer(file, project);
    check(Json::parse(std::ifstream(file)).at("values") == Json{{"runtime.workers", 5}},
          "Save the destination's settings, not the active process configuration");
    check(registry.replaceLayer({{"runtime.pause", true}}, project, true).passed, "Remove pending startup setting");
    registry.applyPending();
    registry.saveLayer(file, project);
    check(registry.get("runtime.workers") == 4 && registry.get("runtime.pause") == true &&
          registry.describe().at("runtime.workers").at("pending") == 2 &&
          Json::parse(std::ifstream(file)).at("values") == Json{{"runtime.pause", true}},
          "A project without the setting must not inherit the previous project's startup value");
}

int main(){try{
    SettingRegistry settings;
    settings.add({"quality.samples","Sample count",4,1.,64.,false,true,false});
    settings.add({"editor.scale","Interface scale",1.0,.75,3.,false,true,false});
    settings.add({"device.name","Selected device",std::string("auto"),{},{},true,false,false});
    settings.add({"runtime.workers","Worker count",2,1.,8.,false,true,true});
    const auto initial = settings.descriptionSnapshot();
    check(initial == settings.descriptionSnapshot(), "Unchanged descriptors must share a snapshot");
    check(settings.set("quality.samples", 6, SettingSource::Console).passed, "Pending setting");
    const auto pending = settings.descriptionSnapshot();
    check(pending->at("quality.samples").at("pending") == 6 && initial->at("quality.samples").at("pending") == 4,
          "A pending edit must publish an independent snapshot");
    settings.applyPending();
    check(settings.descriptionSnapshot()->at("quality.samples").at("value") == 6, "Applied value must be published");
    settings.reset("quality.samples", SettingSource::Console);
    settings.applyPending();
    for(auto source:{SettingSource::DefaultFile,SettingSource::UserFile,SettingSource::Project,SettingSource::CommandLine,SettingSource::Console}){
        check(settings.set("quality.samples",8,source).passed,"Source write");
        check(settings.get("quality.samples")==4,"Writes wait for frame boundary");
        settings.applyPending();check(settings.get("quality.samples")==8,"Boundary applies candidate");
        check(settings.describe().at("quality.samples").at("source")==settingSourceName(source),"Winning source reported");
        settings.reset("quality.samples",source);settings.applyPending();
        check(settings.get("quality.samples")==4,"Source reset restores default");
    }
    check(settings.replaceLayer({{"quality.samples",5}},SettingSource::DefaultFile).passed,"Default file layer");
    check(settings.replaceLayer({{"quality.samples",7}},SettingSource::Project).passed,"Project layer");
    settings.set("quality.samples",10,SettingSource::Console);settings.applyPending();
    check(settings.get("quality.samples")==10,"All precedence layers retained");
    settings.reset("quality.samples",SettingSource::Console);settings.applyPending();
    check(settings.get("quality.samples")==7,"Reset restores project layer");
    check(settings.replaceLayer(Json::object(),SettingSource::Project).passed,"Empty project layer");settings.applyPending();
    check(settings.get("quality.samples")==5,"Project switch clears project values");
    settings.reset("quality.samples",SettingSource::DefaultFile);settings.applyPending();
    settings.set("quality.samples",12,SettingSource::CommandLine);settings.applyPending();
    settings.set("quality.samples",6,SettingSource::UserFile);settings.applyPending();
    check(settings.get("quality.samples")==12,"Lower source preserves command override");
    check(!settings.set("quality.samples",2.5,SettingSource::Console).passed,"Integer type rejects float");
    check(!settings.set("quality.samples",65,SettingSource::Console).passed,"Range rejection");
    check(!settings.set("device.name","other",SettingSource::Console).passed,"Read-only rejection");
    settings.start();check(!settings.set("runtime.workers",3,SettingSource::Console).passed,"Startup-only rejection");
    const auto folder=std::filesystem::temp_directory_path()/"azure settings source";
    std::filesystem::create_directories(folder);const auto file=folder/"settings.json";
    testPresetDefaults(folder / "preset.json");
    testProjectSwitch(folder / "switch.json");
    settings.saveUser(file);
    const auto saved=Json::parse(std::ifstream(file));
    check(saved.at("values").at("quality.samples")==6,"Persistence saves user layer");
    check(!saved.at("values").contains("device.name"),"Read-only field excluded from persistence");
    SettingRegistry reopened;reopened.add({"quality.samples","Sample count",4,1.,64.,false,true,false});
    check(reopened.load(file,SettingSource::UserFile).passed,"User file reload");reopened.applyPending();
    check(reopened.get("quality.samples")==6,"User source restored");
    std::ofstream(file)<<R"({"schemaVersion":1,"values":{"quality.samples":9,"missing":1}})";
    check(!reopened.load(file,SettingSource::UserFile).passed,"Unknown setting fails atomically");
    reopened.applyPending();check(reopened.get("quality.samples")==6,"Partial load preserves values");
    std::ofstream(file)<<R"({"schemaVersion":1.0,"values":{"quality.samples":9}})";
    check(!reopened.load(file,SettingSource::UserFile).passed,"Version requires integer");
    std::ofstream(file)<<R"({"schemaVersion":1,"values":{"quality.samples":9}})";
    check(reopened.load(file,SettingSource::UserFile).passed,"Replacement load succeeds");reopened.applyPending();
    check(reopened.get("quality.samples")==9,"Replacement updates source");
    check(!reopened.replaceLayer({{"quality.samples",10},{"unknown",true}},SettingSource::Console).passed,"Batch validates complete layer");
    reopened.applyPending();check(reopened.get("quality.samples")==9,"Batch failure preserves active value");
    std::ofstream(file)<<"{";
    check(!reopened.load(file,SettingSource::UserFile).passed,"Corrupt settings rejected");
    check(reopened.load(folder/"absent.json",SettingSource::UserFile).passed,"Missing user file uses defaults");
    bool wrongThreadRejected=false;
    std::thread worker([&]{try{settings.get("quality.samples");}catch(const std::exception&){wrongThreadRejected=true;}});worker.join();
    check(wrongThreadRejected,"Registry belongs to owner thread");
    std::filesystem::remove_all(folder);std::cout<<"Setting sources, boundaries and persistence passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
