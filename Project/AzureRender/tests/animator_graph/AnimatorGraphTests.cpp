#include "plugins/animator_graph/AnimatorGraphPlugin.hpp"
#include "plugins/animator_graph/GraphCanvas.hpp"
#include "plugins/animator_graph/GraphDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "editor/shell/AssetEditorActions.hpp"
#include <cmath>
#include <fstream>
#include <iostream>

using namespace azurerender;
using namespace azurerender::animator_graph;
namespace fs = std::filesystem;
namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
std::string bytes(const fs::path& file) {
    std::ifstream source(file,std::ios::binary);
    return {std::istreambuf_iterator<char>(source),{}};
}
void exercise(const fs::path& root) {
    const auto dir = root/"project";
    Project::create(dir,"Animation");
    const auto file = dir/"project.azureproject", asset = dir/"assets"/"graph.azureanim";
    auto project = Json::parse(bytes(file));
    project["plugins"] = {"animator_graph"};
    std::ofstream(file) << project.dump(2);
    const std::string original = R"({
 "schemaVersion":6,"initial":"Idle","parameters":[],"transitions":[],
 "states":[{"name":"Idle","clip":0,"owner":{"notes":["a","b"]}}],
 "extension":{"untouched":true,"numbers":[0.125,9223372036854775807]}
})";
    std::ofstream(asset,std::ios::binary) << original;
    const Json binding{{"asset","assets:/graph.azureanim"}};
    EditorPluginRegistry catalog;
    registerPlugin(catalog);
    auto context = EditorContext::openProject(file);
    EditorSession session(context,catalog);
    const auto edit = [&](const std::string& command, Json args = nullptr, const std::string& merge = "") {
        if (args.is_null()) args = Json::object();
        auto result = session.edit(command,std::move(args),merge);
        if (!result) throw std::runtime_error(command+" failed: "+result.diagnostics.dump());
        return result.value;
    };
    const auto graph = [&] {return edit("animator.describe").at("graph");};
    edit("animator.open",binding);
    {
        auto& document=session.documentService<GraphDocument>();
        const auto choices=document.assetChoices();
        check(std::find(choices.begin(),choices.end(),"assets:/graph.azureanim")!=choices.end() &&
              document.selectedFile(asset)=="assets:/graph.azureanim","Missing mounted animation choice");
        check(document.unusedFile({},false)=="assets:/Motion.azureanim","Bad generated animation path");
        std::ofstream(dir/"assets"/"Motion.json") << "spare";
        check(document.unusedFile({},true)=="assets:/Motion-2.json" &&
              bytes(dir/"assets"/"Motion.json")=="spare","Clobbered an existing export");
        bool rejected=false;
        try { document.unusedFile(dir,false); } catch (const std::exception&) { rejected=true; }
        check(rejected,"Proposed an export outside project mounts");
        rejected=false;
        try { document.selectedFile(file); } catch (const std::exception&) { rejected=true; }
        check(rejected,"Accepted project file as animation");
    }
    edit("animator.save");
    check(bytes(asset) == original,"Unchanged source was rewritten");
    for (const auto type : {"bool","int","float","trigger"})
        edit("animator.parameter.add",{{"fields",{{"name",type},{"type",type}}}});
    check(!session.edit("animator.parameter.add",{{"fields",{{"name","int"},{"type","bool"}}}}),
          "Duplicate parameter accepted");
    for (const auto name : {"Arm/Lift","Home","Arm/Lower"})
        edit("animator.state.add",{{"fields",{{"name",name},{"clip",1},{"loop",false}}}});
    const auto conditions = Json::parse(R"([
      {"parameter":"bool","value":true},{"parameter":"int","op":">=","value":2},
      {"parameter":"float","op":"<","value":0.5},{"parameter":"trigger"}])");
    const Json edge{{"to","Arm/Lift"},{"conditions",conditions},{"blendSeconds",1.},{"afterSeconds",.2}};
    edit("animator.transition.add",{{"fields",edge},{"any",true}});
    const auto wildcard = graph();
    const auto snapshot=[&](){return edit("animator.describe");};
    const auto remove=[&](const Json& edges){
        return session.edit("animator.disconnect",{{"revision",snapshot().at("revision")},{"edges",edges}});
    };
    check(!remove({0}) && !remove({1,2}) && graph()==wildcard,"Invalid batch removed entry or transition");
    check(remove({1}) && graph().at("transitions").empty(),"Grouped disconnect left hidden transitions");
    edit("history.undo");
    check(graph()==wildcard,"Wildcard removal must be one action");
    check(!session.edit("animator.transition.add",{{"fields",{{"from","Arm/Lift"},{"to","Home"},
          {"conditions",conditions}}}}) && graph()==wildcard,"Cycle through wildcard expansion accepted");
    const Json placed=Json::array({Json{{"node",0},{"x",31},{"y",-55}},Json{{"node",2},{"x",7},{"y",10}}});
    edit("animator.arrange",{{"positions",placed},{"revision",snapshot().at("revision")}});
    check(snapshot().at("positions").at("base").size()==2 && graph()==wildcard,"Layout mutated animation");
    edit("history.undo"); check(snapshot().at("positions").empty(),"Layout history missing");
    edit("history.redo"); check(snapshot().at("positions").at("base").size()==2,"Layout redo");
    check(wildcard.at("transitions").size() == 3 && visibleEdges(wildcard).size() == 1,"Any State expansion");
    edit("animator.state.add",{{"fields",{{"name","Extra"}}}});
    check(graph().at("transitions").size() == 4,"New state bypassed wildcard");
    edit("animator.transition.patch",{{"index",0},{"fields",{{"to","Home"}}}});
    for (const auto& row : graph().at("transitions").get<Json::array_t>())
        check(row.at("to") == "Home" && row.at("from") != "Home","Wildcard retarget missed source");
    edit("history.undo");
    edit("history.undo");
    check(graph() == wildcard,"Undo did not restore expanded transitions");
    edit("history.redo");
    edit("animator.state.remove",{{"index",4}});
    check(graph() == wildcard,"State removal changed the wrong edge");
    edit("animator.parameter.patch",{{"index",0},{"fields",{{"name","raise"}}}});
    check(!session.edit("animator.parameter.remove",{{"index",0}}),"Referenced input was removed");
    edit("animator.input",{{"values",{{"raise",true},{"int",2},{"float",.25},{"trigger",true}}}});
    auto clocks = edit("animator.preview",{{"action","step"},{"seconds",.45}}).at("clocks");
    check(clocks.at(0).at("state") == "Arm/Lift" &&
          std::abs(clocks.at(0).at("blend").get<double>()-.25)<1e-5,"Native timed blend");
    edit("animator.state.patch",{{"index",0},{"fields",{{"editorPlaybackRate",2.}}}});
    clocks = edit("animator.preview",{{"action","step"},{"seconds",.25}}).at("clocks");
    check(clocks[0]["time"] == .5,"State preview speed ignored");
    edit("animator.state.entry",{{"index",1}});
    edit("animator.state.patch",{{"index",1},{"fields",{{"name","Arm/Up"}}}});
    check(graph()["initial"]=="Arm/Up" && graph()["transitions"][0]["to"]=="Arm/Up","Rename lost references");
    Json back{{"from","Arm/Lower"},{"to","Idle"},{"conditions",Json::array({Json{{"parameter","trigger"}}})}};
    edit("animator.transition.add",{{"fields",back}});
    back["from"]="Home"; back["to"]="Arm/Lower";
    edit("animator.transition.add",{{"fields",back}});
    back["from"]="Idle"; back["to"]="Home";
    check(!session.edit("animator.transition.add",{{"fields",back}}),"Indirect state cycle accepted");
    const auto beforeDisconnect=graph();
    check(remove({2,3}) && visibleEdges(graph()).size()==1,"Atomic transition batch");
    edit("history.undo"); check(graph()==beforeDisconnect,"Batch undo lost an edge");
    edit("history.redo"); check(visibleEdges(graph()).size()==1,"Batch redo");
    edit("history.undo");
    GraphCanvas view(graph(),nullptr);
    const auto layout = ui::NodeGraphCanvas::layout(view.data);
    check(layout.groups.size()==1 && layout.nodes.size()==6 && layout.edges.size()==4,"Grouped cyclic layout");
    for (int i=1; i<=4; ++i)
        edit("animator.layer.add",{{"fields",{{"id","Layer"+std::to_string(i)}}}});
    edit("animator.layer.patch",{{"layer",2},{"fields",{{"weight",.25}}}},"gain");
    edit("animator.layer.patch",{{"layer",2},{"fields",{{"weight",.5}}}},"gain");
    session.edits().endContinuousEdit();
    edit("history.undo");
    check(graph()["graphLayers"][1]["weight"] == 1.,"Drag was not merged");
    edit("history.redo");
    edit("animator.layer.patch",{{"layer",2},{"fields",{{"blendMode","additive"},{"weightParameter","float"},
        {"mask",Json::array({Json{{"path","Root/Arm"},{"weight",.75}}})}}}});
    edit("animator.layer.move",{{"layer",2},{"index",1}});
    edit("animator.state.add",{{"layer",1},{"fields",{{"name","Palm"}}}});
    check(graph()["graphLayers"][0]["graph"]["states"].size() == 2,"Wrong subgraph");
    const auto expected = graph();
    check(!session.edit("animator.open",binding),"Discarded unsaved edits");
    edit("animator.save",{{"copy","assets:/runtime.json"}});
    check(Json::parse(bytes(dir/"assets/runtime.json")) == expected && edit("animator.describe").at("dirty"),
          "Export changed current graph or its save point");
    check(!session.edit("animator.save",{{"copy","assets:/runtime.json"}}),"Overwrote existing export");
    check(!session.edit("animator.layer.patch",{{"layer",2},{"fields",{{"weight",2.}}}}),"Invalid layer weight");
    check(!session.edit("animator.state.remove",{{"index",0},{"revision",0}}),"Stale edit");
    check(expected == graph() && bytes(asset) == original,"Rejection mutated document");
    edit("animator.save");
    check(Json::parse(bytes(asset))==expected,"Save changed graph");
    edit("history.undo");
    check(edit("animator.describe").at("dirty") == true,"Undo across save lost dirty flag");
    edit("history.redo");
    check(edit("animator.describe").at("dirty") == false,"Redo across save lost save point");
    edit("animator.open",binding);
    check(graph() == expected && !context->canUndo(),"Reload left stale history");
    check(expected.at("extension")==Json::parse(original).at("extension") &&
          expected.at("states").at(0).at("owner")==Json::parse(original)["states"][0]["owner"],"Lost source metadata");
    edit("animator.layer.remove",{{"layer",4}});
    std::ofstream(asset)<<"external";
    check(!session.edit("animator.save") && bytes(asset) == "external","Overwrote concurrent edit");
    check(!session.edit("animator.open",{{"asset","assets:/graph.azureanim"},{"discard",true}}) &&
          edit("animator.describe").at("layers") == 4,"Invalid reload lost active graph");
    check(!session.edit("animator.open",{{"asset","assets:/../bad.azureanim"},{"create",true},{"discard",true}}),
          "Created graph outside mount");
    edit("animator.open",{{"asset","assets:/new.azureanim"},{"create",true},{"discard",true}});
    edit("animator.save");
    check(fs::exists(dir/"assets/new.azureanim"),"New graph not written");

    const auto* editor=session.assetEditors().forComponent("azure.animator");
    check(editor && editor->createMenuLabel=="Animator Controller" && editor->openButtonLabel=="Open in Animator" &&
          editor->panelId=="animator-graph" && session.plugins().panels().front()->title()=="Animator" &&
          session.plugins().windowGroups().at("Animation")==std::vector<std::string>{"animator-graph"},
          "Missing Animator menu or Inspector registration");
    fs::create_directory(dir/"assets"/"Controllers");
    const auto [id,path]=asset_creation::createRegistered(session,*editor,"assets:/Controllers");
    const auto [second,other]=asset_creation::createRegistered(session,*editor,"assets:/Controllers");
    check(id!=second && path!=other && fs::path(path).extension()==".azureanim" &&
          session.assetEditors().find("unknown",path)==editor,"Controller extension or name collision");
    const auto originalFile=bytes(context->assets().resolve(id));
    check(!session.edit(editor->createOperation,{{"destination",path}}) &&
          bytes(context->assets().resolve(id))==originalFile,"Create overwrote a controller");
    asset_editor::activate(session,*editor,{{"asset",id}});
    check(session.workspace().consumePanelFocus("animator-graph") && graph()==Json::parse(originalFile),
          "Opening an indexed controller did not activate Animator");
    for (const auto name:{"A","B","C"})
        edit("animator.state.add",{{"fields",{{"name",name}}},{"position",{-31,45}}});
    edit("animator.state.entry",{{"index",2}});
    const auto beforeBatch=snapshot();
    const auto erase=[&](Json indices) {
        return session.edit("animator.state.remove-many",{{"revision",beforeBatch.at("revision")},{"indices",indices}});
    };
    check(!erase({1,5}) && !erase({0,1,2,3}) && snapshot().at("positions")==beforeBatch.at("positions") &&
          graph()==beforeBatch.at("graph"),"Invalid batch partially removed states");
    check(erase({1,2}) && graph()["states"].size()==2 && graph()["initial"]=="Idle" &&
          graph()["states"][1]["name"]=="C" && snapshot()["positions"]["base"]["3"]==Json::array({-31,45}),
          "Removing the default state broke entry or layout");
    check(!erase({1}),"Stale state index accepted");
    edit("history.undo");
    check(graph()==beforeBatch.at("graph") && snapshot()["positions"]==beforeBatch.at("positions"),
          "Batch undo missed state positions or default");
    edit("history.redo");
    edit("animator.save");
    check(Json::parse(bytes(context->assets().resolve(id)))==graph(),"Saved the wrong controller");
    edit("node.create",{{"id","empty-object"}});
    const auto savedController=bytes(context->assets().resolve(id));
    check(!session.edit("animator.attach",{{"node","empty-object"},{"revision",snapshot().at("revision")}}) &&
          !fs::exists(context->project().resolve(path+".json")) && bytes(context->assets().resolve(id))==savedController &&
          context->componentData("empty-object","azure.animator").is_null(),
          "Attaching to a missing model changed the controller or object");
    const auto attached=edit("animator.create",{{"node","empty-object"},{"destination","assets:/Empty.azureanim"}});
    const auto controller=attached.at("asset").get<std::string>();
    check(context->componentData("empty-object","azure.animator").value("asset","").empty() &&
          fs::is_regular_file(context->assets().resolve(controller)),"Non-animated object received an invalid clip");
    edit("history.undo");
    check(context->componentData("empty-object","azure.animator").is_null() &&
          fs::is_regular_file(context->assets().resolve(controller)),"Undo attachment deleted the controller");
    edit("history.redo");
    asset_editor::activate(session,*editor,{{"node","empty-object"}});
    check(!snapshot()["opened"] && session.workspace().consumePanelFocus("animator-graph"),
          "Unbound Inspector button did not open the empty Animator");
    check(!session.edit("animator.create",{{"node","missing"},{"destination","assets:/Rejected.azureanim"}}) &&
          !fs::exists(dir/"assets/Rejected.azureanim"),"Stale selection left a partial controller");

    auto linked=Json::parse(original);
    linked["editorRuntimeCopy"]=true;
    const auto source=dir/"assets/Linked.azureanim", companion=dir/"assets/Linked.azureanim.json";
    std::ofstream(source,std::ios::binary) << linked.dump();
    std::ofstream(companion,std::ios::binary) << linked.dump();
    context->assets().refresh();
    check(session.assetEditors().find("animation","Linked.azureanim.json")==editor &&
          session.assetEditors().find("animation","other.json")!=editor,"Unexpected JSON editor override");
    asset_editor::activate(session,*editor,{{"asset",context->assets().idForPath("assets:/Linked.azureanim.json")}});
    check(snapshot().at("asset")=="assets:/Linked.azureanim","Runtime copy opened as an independent asset");
    edit("animator.state.add",{{"fields",{{"name","Run"}}}});
    std::ofstream(companion,std::ios::binary) << linked.dump()+"\n";
    check(!session.edit("animator.save") && bytes(source)==linked.dump() && bytes(companion)==linked.dump()+"\n" &&
          snapshot().at("dirty"),"Changed runtime copy was overwritten or source was partially saved");
    std::ofstream(companion,std::ios::binary) << linked.dump();
    edit("animator.save");
    check(bytes(companion)==bytes(source) && Json::parse(bytes(source))==graph(),"Paired save lost edits");
    edit("animator.save",{{"copy","assets:/Detached.azureanim"}});
    edit("animator.open",{{"asset","assets:/Detached.azureanim"}});
    check(!graph().contains("editorRuntimeCopy") && graph().at("states").size()==2,"Export needs the original pair");
}
}
int main() try {
    const auto root = fs::temp_directory_path()/("animator-"+newDocumentIdentity());
    check(fs::create_directory(root),"Temporary path unavailable");
    exercise(root);
    fs::remove_all(root);
    std::cout << "Animator graph commands, wildcards, layers, playback, history and round trip passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
