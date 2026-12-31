#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "plugins/animator_graph/AnimatorGraphPlugin.hpp"
#include "plugins/audio_mixer/AudioMixerPlugin.hpp"
#include "plugins/narrative/NarrativePlugin.hpp"
#include "plugins/ui_editor/UiEditorPlugin.hpp"
#include "plugins/vfx_editor/VfxEditorPlugin.hpp"
#include <fstream>
#include <iostream>

using namespace azurerender;
namespace {
namespace fs=std::filesystem;
using Json=nlohmann::json;
void check(bool ok,const char* message) { if (!ok) throw std::runtime_error(message); }

std::string bytes(const fs::path& path) {
    std::ifstream input(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(input),{}};
}

std::shared_ptr<EditorContext> project(const fs::path& root, Json packages) {
    Project::create(root,"Packages");
    const auto file=root/"project.azureproject";
    auto manifest=Json::parse(bytes(file));
    manifest["plugins"]=std::move(packages);
    manifest["startupScene"]="assets:/demo.azurelevel";
    std::ofstream(file)<<manifest;
    std::ofstream(root/"assets/demo.azurelevel")<<R"({
        "schemaVersion":1,"id":"demo","sceneType":"sample",
        "resources":[{"id":"shape","asset":"engine:/assets_public/scene_inspector/assets/cube.gltf"}],
        "nodes":[{"id":"block","resourceId":"shape","components":{}}]
    })";
    return EditorContext::openProject(file);
}

Json edit(EditorSession& session,const std::string& name,Json args=Json::object()) {
    const auto result=session.edit(name,args);
    if (!result) throw std::runtime_error(name+" "+result.diagnostics.dump());
    return result.value;
}

void documents(const fs::path& root) {
    EditorPluginRegistry registry;
    ui_editor::registerPlugin(registry);
    animator_graph::registerPlugin(registry);
    audio_mixer::registerPlugin(registry);
    const auto context=project(root/"documents",{"ui-editor","audio_mixer","animator_graph"});
    const auto other=project(root/"empty",Json::array());
    const auto assets=root/"documents/assets";
    const auto file=assets/"graph.azureanim";
    std::ofstream(file)<<R"({"schemaVersion":6,"initial":"Idle","parameters":[],"transitions":[],
        "states":[{"name":"Idle","clip":0}]})";
    fs::copy_file(context->scenePath(),assets/"second.azurelevel");
    const auto initial=bytes(context->scenePath());
    const auto modified=fs::last_write_time(context->scenePath());
    EditorSession s(context,registry);
    s.setRecentProjectsPath(root/"recent.json");
    check(edit(s,"document.dirty")["count"]==0,"Unopened tools should be clean");
    const auto originalManifest=bytes(context->project().file);
    edit(s,"package.set",{{"id","audio-mixer"},{"enabled",false}});
    edit(s,"ui.open",{{"document","assets:/new.rml"},{"create",true}});
    s.pollTasks();
    check(!edit(s,"package.list")["error"].get<std::string>().empty() &&
          bytes(context->project().file)==originalManifest && s.edits().registry().find("mixer.control"),
          "Late document change must cancel a pending remount before publication");
    edit(s,"ui.insert",{{"kind","text"}});
    edit(s,"animator.open",{{"asset","assets:/graph.azureanim"}});
    edit(s,"animator.parameter.add",{{"fields",{{"name","flag"},{"type","bool"}}}});
    const auto first=context->documentId();
    const auto second=s.openDocument("assets:/second.azurelevel");
    s.pollTasks();
    check(!s.edit("document.close",{{"id",first}}),"Inactive dirty tab closed without a decision");
    edit(s,"mixer.control",{{"bus","BGM"},{"gain",.25}});
    const auto report=edit(s,"document.dirty");
    check(report["pluginCount"]==3 && report["sceneCount"]==0 && report["documents"].size()==2,
          "Expected UI, graph and mix in two clean scene tabs");
    check(!s.edit("package.set",{{"id","ui-editor"},{"enabled",false}}),"Dirty package unloaded");
    s.requestProject(other);
    check(s.documentGuard().state()==DocumentActionState::AwaitingDecision,"Project change skipped guard");
    edit(s,"document.decision",{{"value","cancel"}});
    s.pollTasks();
    check(edit(s,"document.dirty")["count"]==3,"Cancel lost plugin data");
    check(edit(s,"document.save-all")["saved"]==3 && !s.documents().dirtyExcept(),"Save all across tabs");
    check(fs::file_size(assets/"new.rml")>0 && fs::file_size(assets/"Mix.azuremix")>0 &&
          Json::parse(bytes(file))["parameters"].size()==1,"Package files missing");
    check(bytes(context->scenePath())==initial && fs::last_write_time(context->scenePath())==modified,
          "Plugin-only save touched scene");
    check(edit(s,"document.save-all")["saved"]==0,"Clean save-all must be idempotent");
    edit(s,"mixer.control",{{"bus","BGM"},{"gain",.4}});
    const auto mix=assets/"Mix.azuremix";
    const auto saved=bytes(mix);
    std::ofstream(mix,std::ios::binary)<<"external change";
    check(s.requestWindowClose() && !s.closeReady(),"Exit ignored unsaved mix");
    check(!s.resolveDocumentAction(DocumentDecision::Save) &&
          s.documentGuard().state()==DocumentActionState::Failed && s.documents().dirtyPlugins() &&
          bytes(mix)=="external change","Conflicting write must keep the document open");
    check(s.resolveDocumentAction(DocumentDecision::Cancel),"Cancel from failed state");
    std::ofstream(mix,std::ios::binary)<<saved;
    edit(s,"node.create",{{"id","authored"}});
    check(edit(s,"document.dirty")["count"]==2,"Mixed scene and plugin changes");
    s.requestProject(other);
    check(s.resolveDocumentAction(DocumentDecision::Save),"Retry project save");
    s.pollTasks();
    check(&s.context()==other.get() && bytes(mix)!=saved && !s.documents().dirtyPlugins() &&
          !s.edits().registry().find("mixer.control"),"Project switch failed to save and detach");
    check(second!=first && bytes(assets/"second.azurelevel").find("authored")!=std::string::npos,
          "Inactive tabs must not receive active scene edits");
}

void previews(const fs::path& root) {
    EditorPluginRegistry registry;
    narrative::registerPlugin(registry);
    vfx_editor::registerPlugin(registry);
    auto context=project(root/"previews",{"vfx-editor","narrative"});
    EditorSession s(context,registry);
    const auto* original=s.plugins().service<ISceneViewSource>();
    check(original && edit(s,"preview.modes")["active"]=="narrative","Default preview selection");
    check(!s.edit("vfx.preview",{{"action","play"}}) && s.plugins().service<ISceneViewSource>()==original,
          "Rejected transport stole preview");
    edit(s,"vfx.create",{{"id","jet"}});
    const auto content=context->documentContent();
    edit(s,"vfx.preview",{{"action","seek"},{"seconds",1.25}});
    const auto* particles=s.plugins().service<ISceneViewSource>();
    check(particles && particles!=original && particles->sceneSample().scene &&
          edit(s,"preview.modes")["active"]=="vfx-editor","Independent emitter view missing");
    edit(s,"preview.mode",{{"id","narrative"}});
    check(!s.edit("preview.mode",{{"id","missing"}}) && s.plugins().service<ISceneViewSource>()==original,
          "Unknown mode displaced original provider");
    edit(s,"preview.mode",{{"id","vfx-editor"}});
    check(edit(s,"vfx.describe")["seconds"]==1.25 && s.plugins().service<ISceneViewSource>()==particles &&
          context->documentContent()==content,"Switch modified clock or authored state");
    edit(s,"package.set",{{"id","vfx-editor"},{"enabled",false}});
    s.pollTasks();
    check(edit(s,"preview.modes")["active"]=="narrative" && !s.edits().registry().find("vfx.preview"),
          "Unloading selected source left a dangling preview");
}
}

int main() try {
    const auto root=fs::temp_directory_path()/("package-integration-"+newDocumentIdentity());
    documents(root);
    previews(root);
    fs::remove_all(root);
    std::cout<<"Package documents and preview switching passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
