#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "plugins/narrative/NarrativePlugin.hpp"
#include "plugins/narrative/stages/StoryDirectorPlayback.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/GameRuntime.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using namespace azurerender;
namespace fs = std::filesystem;
constexpr auto director = "azure.story-director";

void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

Json read(const fs::path& file) {
    std::ifstream in(file);
    return Json::parse(in);
}

Json run(EditorSession& session, const std::string& operation, Json args = Json::object()) {
    const auto result = session.edit(operation, std::move(args));
    require(bool(result), operation + " " + session.lastError());
    return result.value;
}

EditorPluginRegistry plugins() {
    EditorPluginRegistry registry;
    narrative::registerPlugin(registry);
    return registry;
}

Json graphEdit(EditorSession& session, const std::string& action, Json args) {
    args["generation"]=run(session,"story.describe").at("generation");
    return run(session,"story.graph."+action,std::move(args));
}

void graph(EditorSession& editor, const fs::path& path, const std::string& directorId) {
    const auto describe=[&]{return run(editor,"story.describe");};
    const auto saved=read(path);
    const auto initial=describe();
    require(!editor.edit("story.graph.remove",{{"nodes",{"start"}},{"generation",initial.at("generation")}}),
            "Deleted the only node");
    const auto added=graphEdit(editor,"create",{{"kind","dialogue"},{"x",-61.25},{"y",302.5}});
    const std::string line=added.at("node");
    auto info=describe();
    require(info.at("positions").at(line)==Json::array({-61.25,302.5}) && info.at("dirty") && read(path)==saved,
            "Creation lost coordinates or implicitly saved the asset");
    require(!editor.edit("story.graph.remove",{{"nodes",{line}},{"generation",initial.at("generation")}}),
            "Accepted a stale delete");
    run(editor,"history.undo");
    info=describe();
    require(!info.at("dirty") && info.at("document")==initial.at("document") && info.at("positions").empty(),
            "Undo did not restore layout and graph together");
    run(editor,"history.redo");
    run(editor,"story.node.patch",{{"node",line},{"field","text"},{"value","A second line."}});
    graphEdit(editor,"route",{{"node","start"},{"next",line},{"input","in"}});
    graphEdit(editor,"entry",{{"node",line}});
    const auto copy=graphEdit(editor,"duplicate",{{"node",line},{"x",12},{"y",34}}).at("node");
    const auto branch=graphEdit(editor,"create",{{"kind","choice"},{"x",321},{"y",76}}).at("node");
    require(describe().at("pendingRoutes") && !editor.edit("story.save") && read(path)==saved,
            "Unwired choice reached disk");
    const auto draftReport=run(editor,"story.check");
    require(draftReport.at("nodes")==4 && draftReport.at("errors")!=0 && read(path)==saved,
            "Story diagnostics skipped the current draft");
    graphEdit(editor,"route",{{"node",branch},{"choice",0},{"next",line},{"input","in"}});
    graphEdit(editor,"route",{{"node",branch},{"choice",1},{"next",copy},{"input","in"}});
    require(!describe().at("pendingRoutes"),"Wired choices remained drafts");
    const auto wired=describe();
    require(run(editor,"story.check").at("errors")==0,"Valid branches failed diagnostics");
    auto wait=graphEdit(editor,"create",{{"kind","command"},{"type","Wait"},{"x",20},{"y",214}}).at("node");
    graphEdit(editor,"arrange",{{"positions",Json::array({{{"node",line},{"x",240},{"y",-15}}})}});
    graphEdit(editor,"remove",{{"nodes",Json::array({copy})}});
    require(!describe().at("positions").contains(copy.get<std::string>()),"Removed draft node retained a position");
    graphEdit(editor,"discard",Json::object());
    require(describe().at("positions")==wired.at("positions") && describe().at("document")==wired.at("document"),
            "Discard did not restore layout and graph together");
    run(editor,"history.undo");
    require(describe().at("pendingRoutes"),"Undo lost the pending draft");
    graphEdit(editor,"discard",Json::object());
    require(describe().at("positions")==wired.at("positions"),"Undo lost the original layout");
    wait=graphEdit(editor,"create",{{"kind","command"},{"type","Wait"},{"x",20},{"y",214}}).at("node");
    graphEdit(editor,"route",{{"node",wait},{"output","done"},{"next",branch},{"input","in"}});
    graphEdit(editor,"disconnect",{{"edges",Json::array({{{"node","start"}}})}});
    require(!describe().at("pendingRoutes"),"Simple disconnection left an invalid ending");
    graphEdit(editor,"route",{{"node","start"},{"next",wait},{"input","in"}});
    run(editor,"story.save");
    const auto disk=read(path).at("value");
    require(disk.at("start")==line && !describe().at("dirty") && disk.at("editorPositions")==describe().at("positions"),
            "Saving did not persist entry and layout");
    graphEdit(editor,"remove",{{"nodes",Json::array({copy,branch,wait,line})}});
    info=describe();
    require(info.at("positions").empty() && info.at("document").at("start")=="start" &&
            info.at("document").at("nodes").front().at("ending") && !info.at("pendingRoutes"),
            "Delete left dangling references or missed an entry fallback");
    run(editor,"history.undo");
    require(!describe().at("dirty") && read(path).at("value")==disk,"Undo across Save rewrote the asset");
    run(editor,"story.revert");
    require(describe().at("positions")==disk.at("editorPositions"),"Reload lost graph layout");
    const auto& views=editor.plugins().views();
    const auto status=[&]{return views.observations.at("storyPlayback")();};
    editor.context().setComponentField(director,"playOnAwake",true);
    editor.context().setComponentField(director,"entryNode","start");
    require(editor.execute(EditorCommand::Play),"Cannot start the authored story");
    views.endFrame.at("story-director")();
    auto& player=editor.game()->services().get<narrative::StoryDirectorPlayback>();
    require(player.active() && player.active()->current().id=="start","Component entry override ignored");
    player.advance();
    require(status().at("instances").front().at("waiting"),"Wait was not executed");
    for (int i=0;i<80;++i) editor.advance(1./60.);
    require(player.active() && player.active()->current().id==branch && player.active()->options().size()==2,
            "Action did not reach the branch: "+status().dump());
    player.advance(player.active()->options().back()->id);
    require(player.active()->current().id==copy && player.active()->current().text=="A second line.",
            "Wrong choice or duplicate content");
    require(editor.execute(EditorCommand::Stop),"Could not stop Play");
    editor.context().setComponentField(director,"entryNode","");
    run(editor,"story.preview.play",{{"node",branch}});
    require(status().at("instances").front().at("node")==branch && editor.execute(EditorCommand::Stop),
            "Play From Here ignored its start");
    require(run(editor,"story.open",{{"node",directorId}}).at("node")==directorId,"Inspector did not reopen director");
}

void switching(EditorSession& editor,const std::string& asset,const std::string& node,const fs::path& root) {
    const auto describe=[&]{ return run(editor,"story.describe"); };
    auto& context=editor.context();
    const auto previous=describe();
    const auto nested=run(editor,"story.create",{{"destination","Assets/Stories/Opening.story.azluadata"}});
    const std::string other=nested.at("asset");
    const auto path=root/"assets"/"Stories"/"Opening.story.azluadata";
    require(context.assets().resolve(other)==path && nested.at("node")=="" &&
            describe().at("director")=="" && context.scene().nodes.size()==1,"Independent Project creation");
    require(run(editor,"story.scene").at("asset")==asset,"Follow Scene ignored the existing director");
    require(run(editor,"story.open",{{"asset",other}}).at("asset")==other,"Project open did not override scene");
    require(!editor.edit("story.open",{{"node","missing"}}) && !editor.edit("story.open",{{"asset","assets:/Scene.azurelevel"}})
            && !editor.edit("story.open",{{"node",node},{"asset",other}}) && describe().at("asset")==other,
            "Failed opens replaced the active document");

    std::ofstream(path)<<"{}";
    require(!editor.edit("story.attach") && context.scene().nodes.size()==1 && describe().at("director")=="",
            "Invalid files must not leave a director in the scene");
    std::ofstream(path)<<Json{{"schemaVersion",1},{"value",describe().at("document")}}.dump(2)<<'\n';
    run(editor,"story.source.reload");
    run(editor,"story.node.patch",{{"node","start"},{"field","text"},{"value","Local draft"}});
    require(!editor.edit("story.open",{{"node",node}}) && !editor.edit("story.scene") &&
            !editor.edit("story.create") && describe().at("dirty"),"Lost unsaved changes on switch");
    auto external=read(path);
    external["value"]["nodes"][0]["text"]="A change on disk";
    std::ofstream(path)<<external;
    require(!editor.edit("story.save") && read(path)==external && describe().at("dirty"),
            "Save replaced an external edit");
    run(editor,"story.revert");
    require(!describe().at("dirty") && describe().at("document")==external.at("value"),"Revert did not reload disk");
    run(editor,"variable-set",{{"id","score"},{"value",1},{"create",true}});
    require(run(editor,"story.variable.references").at("variables").contains("score"),"Standalone variable references");
    run(editor,"variable-remove",{{"id","score"},{"expected",1}});
    require(editor.execute(EditorCommand::Save) && !describe().at("dirty"),"Save skipped narrative changes");
    require(!editor.edit("story.create",{{"destination","assets:/Occupied.story.azluadata"},
                    {"attachToScene",true},{"node",node}}) &&
            !fs::exists(root/"assets"/"Occupied.story.azluadata") &&
            !fs::exists(root/"assets"/"Occupied.story.azluadata.azmeta") &&
            context.componentData(node,director).at("storyAsset")==asset,
            "Failed attachment left a file, metadata or replaced a component");
    run(editor,"story.open",{{"node",node}});
    require(describe().at("document")==previous.at("document"),"Inspector did not restore first asset");
    context.selectNode(0);
    context.setComponentField(director,"storyAsset",other);
    require(describe().at("asset")==other,"Inspector reference change did not rebind Story Graph");
    run(editor,"story.node.patch",{{"node","start"},{"field","text"},{"value","Keep my changes"}});
    context.setComponentField(director,"storyAsset",asset);
    const auto retained=describe();
    require(retained.at("asset")==other && retained.at("director")=="" && retained.at("dirty"),
            "An Inspector reassignment displaced a dirty Story Asset");
    run(editor,"story.save");
    require(read(path).at("value").at("nodes").front().at("text")=="Keep my changes" &&
            describe().at("asset")==asset && describe().at("director")==node,
            "Save must publish only the edited file and resume following the director");
    context.setComponentField(director,"storyAsset",other);
    run(editor,"story.node.patch",{{"node","start"},{"field","text"},{"value","Temporary"}});
    context.setComponentField(director,"storyAsset",asset);
    require(describe().at("asset")==other,"Lost the unsaved document");
    run(editor,"story.revert");
    require(describe().at("asset")==asset && describe().at("document")==previous.at("document"),
            "Revert must resume following the director without replacing either file");
    context.setComponentField(director,"entryNode","missing");
    require(editor.execute(EditorCommand::Play),"Invalid entry prevented entering Play");
    const auto& views=editor.plugins().views();
    views.endFrame.at("story-director")();
    const auto invalid=views.observations.at("storyPlayback")();
    require(!invalid.at("playing") && !invalid.at("error").empty() && editor.execute(EditorCommand::Stop),
            "Invalid entry played an unrelated line");
    context.setComponentField(director,"entryNode","");
    context.setComponentField(director,"enabled",false);
    require(editor.execute(EditorCommand::Play),"Cannot play with a disabled director");
    views.endFrame.at("story-director")();
    require(!views.observations.at("storyPlayback")().at("playing") && editor.execute(EditorCommand::Stop),
            "Disabled component started playback");

    context.createNode({});
    const auto selected=context.selectedNode()->id;
    const auto attached=run(editor,"story.create",{{"attachToScene",true},{"node",selected}});
    require(context.scene().nodes.size()==2 && context.selectedNode()->id==selected &&
            context.componentData(selected,director).at("storyAsset")==attached.at("asset") &&
            describe().at("director")==selected,"Explicit selection added a second object");
    run(editor,"history.undo");
    require(!context.componentData(selected,director).is_object() && describe().at("director")==node,
            "Undo did not recover the previous director");
    run(editor,"history.redo");
    require(context.componentData(selected,director).at("storyAsset")==attached.at("asset"),"Redo failed after rebind");
    context.selectNode(0);
    context.setComponentField(director,"enabled",true);
    context.setComponentField(director,"storyAsset",attached.at("asset"));
    require(editor.execute(EditorCommand::Play),"Cannot start two directors");
    views.endFrame.at("story-director")();
    views.endFrame.at("story-director")();
    auto& multiple=editor.game()->services().get<narrative::StoryDirectorPlayback>();
    const auto instances=multiple.status().at("instances");
    require(instances.size()==2 && instances[0].at("director")!=instances[1].at("director") &&
            instances[0].at("asset")==instances[1].at("asset"),"Director state was shared or mounted twice");
    multiple.advance();
    require(multiple.active() && multiple.active()->current().id=="start","Directors shared their cursor");
    multiple.advance();
    require(!multiple.active() && editor.execute(EditorCommand::Stop),"Two independent endings did not finish");
    require(editor.execute(EditorCommand::Simulate),"Simulate unavailable");
    views.endFrame.at("story-director")();
    require(views.observations.at("storyPlayback")().at("instances").empty() && editor.execute(EditorCommand::Stop),
            "Simulate started a director");
}

void exercise(const fs::path& root) {
    const auto file = root / "project.azureproject";
    auto manifest = read(file);
    manifest["plugins"] = {"narrative"};
    std::ofstream(file) << manifest;
    auto context = EditorContext::openProject(file);
    EditorSession editor(context, plugins());
    // Check the precise factory diagnostic before the shell localizes project-open errors.
    try {
        EditorPlugins::prepare(EditorPluginRegistry{},editor,*context);
        throw std::runtime_error("A missing narrative factory was accepted");
    } catch (const std::invalid_argument& error) {
        require(std::string(error.what())=="Unavailable editor plugin: narrative",error.what());
    }
    require(!run(editor,"story.describe").at("bound").get<bool>(), "The empty scene already had a story");
    for (const auto* invalid : {"Assets/../Escape.story.azluadata","assets:/ordinary.azluadata","packages:/Other.story.azluadata"})
        require(!editor.edit("story.create",{{"destination",invalid}}),"Invalid destination accepted");
    const auto created = run(editor,"story.create",{{"attachToScene",true}});
    const std::string asset = created.at("asset"), node = created.at("node");
    const auto path = context->assets().resolve(asset);
    require(fs::is_regular_file(path) && context->assets().idForPath(created.at("destination")) == asset,
            "The new asset was not indexed");
    require(!editor.edit("story.create",{{"destination",created.at("destination")}}),"Existing source overwritten");
    const auto definition = runtimeComponentRegistry().describe(director);
    require(definition.at("label") == "Story Director" && definition.at("category") == "Narrative" &&
            definition.at("properties").at(0).at("reference") == "asset", "Story Director metadata");
    const auto data = context->componentData(node,director);
    require(context->scene().nodes.size()==1 && context->selectedNode()->name=="Story Director" &&
            context->selectedNode()->resourceId.empty() && context->assets().resolveReference(data.at("storyAsset"))==path &&
            data.at("playOnAwake")==true && data.at("entryNode")=="", "Director was not attached to an empty object");
    const auto book = read(path).at("value");
    require(book.at("storyVersion")==2 && book.at("nodes").front().at("id")==book.at("start") &&
            book.at("chapters").front().at("scenes").front().at("nodes").front()==book.at("start"),
            "Invalid playable Story v2 outline");
    require(run(editor,"story.describe").at("document")==book && run(editor,"story.check").at("errors")==0,
            "New story was not immediately editable");
    require(editor.plugins().windowGroups().at("Narrative")==std::vector<std::string>{"story-writing"},
            "Window category");
    const auto* desc = editor.assetEditors().forComponent(director);
    require(desc && desc==editor.assetEditors().find("lua-data",path.filename().u8string()) &&
            desc->panelId=="story-writing" && desc->createMenuLabel=="Story Asset" &&
            desc->createOperation=="story.create" && desc->label=="Story Graph", "Asset registration");
    require(editor.assetEditors().find("lua-data","other.azluadata")!=desc, "Unrelated data sent to Story Graph");
    run(editor,"history.undo");
    require(context->scene().nodes.empty() && fs::exists(path),"Undo should detach while keeping the asset");
    run(editor,"history.redo");
    require(context->componentData(node,director)==data,"Redo did not restore the complete director");
    run(editor,"document.save");
    EditorSession reopened(EditorContext::openProject(file),plugins());
    require(run(reopened,"story.source.reload").at("asset")==asset,"Cold reload missed a saved director");
    require(run(reopened,"story.source.status").at("asset")==asset,"Scene component did not load automatically");
    require(run(reopened,"story.describe").at("document")==book, "Load from saved scene");
    const auto& views = reopened.plugins().views();
    const auto status = [&] { return views.observations.at("storyPlayback")(); };
    require(reopened.execute(EditorCommand::Play), "Play failed: "+reopened.lastError());
    views.endFrame.at("story-director")();
    const auto active = status();
    require(active.at("playing") && active.at("instances").front().at("node")==book.at("start") &&
            active.at("instances").front().at("director")==node, "Director did not start: "+active.dump());
    reopened.game()->services().get<narrative::StoryDirectorPlayback>().advance();
    require(!status().at("playing") && reopened.execute(EditorCommand::Stop), "Ending did not stop");
    require(status().at("instances").empty(), "Runtime leaked across Stop");
    reopened.context().selectNode(0);
    reopened.context().setComponentField(director,"playOnAwake",false);
    require(reopened.execute(EditorCommand::Play),"Cannot play a disabled director");
    views.endFrame.at("story-director")();
    require(!status().at("playing") && reopened.execute(EditorCommand::Stop), "playOnAwake=false ignored");
    run(reopened,"story.preview.play",{{"node",book.at("start")}});
    require(status().at("playing") && reopened.execute(EditorCommand::Stop), "Explicit preview did not start");
    graph(reopened,path,node);
    switching(reopened,asset,node,root);
}
}

int main(int argc, char** argv) try {
    if (argc!=2) throw std::invalid_argument("Expected the empty project template");
    const auto root = fs::temp_directory_path()/("story-director-"+azurerender::newDocumentIdentity());
    fs::create_directories(root/"assets");
    fs::copy_file(fs::path(argv[1])/"project.azureproject",root/"project.azureproject");
    fs::copy_file(fs::path(argv[1])/"assets"/"Scene.azurelevel",root/"assets"/"Scene.azurelevel");
    exercise(root);
    fs::remove_all(root);
    std::cout<<"PASS Story Director\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr<<error.what()<<'\n';
    return 1;
}
