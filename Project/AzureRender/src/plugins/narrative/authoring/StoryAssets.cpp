#include "StoryAssets.hpp"
#include "StorySourceFiles.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/stages/StoryAsset.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditTransaction.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "editor/shell/AssetCreation.hpp"
#include "runtime/StoryDirector.hpp"

#include <algorithm>
#include <filesystem>

namespace azurerender::story {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Director = game::StoryDirector;

Json initialStory() {
    const Json line = {{"id","start"},{"speaker","Narrator"},{"text","Your story begins here."},
                       {"duration",1.5},{"ending",true}};
    const Json scene = {{"id","scene-1"},{"title","Scene 1"},{"nodes",{"start"}}};
    const Json chapter = {{"id","chapter-1"},{"title","Chapter 1"},{"scenes",Json::array({scene})}};
    return {{"storyVersion",2},{"id","story-"+newDocumentIdentity()},{"revision",1},{"start","start"},
            {"chapters",Json::array({chapter})},{"nodes",Json::array({line})},{"variables",Json::object()}};
}

std::string destination(const Project& project, const Json& args) {
    if (!args.contains("destination"))
        return asset_creation::nextPath(project,"assets:/","NewStory",assetExtension);
    auto path = args.at("destination").get<std::string>();
    if (path.rfind("Assets/",0)==0 || path.rfind("assets/",0)==0) path = "assets:/" + path.substr(7);
    if (path.rfind("assets:/",0)!=0 || path.find('\\')!=path.npos || path.find('\0')!=path.npos ||
        path.find("//")!=path.npos || !isStoryPath(path))
        throw EditRejection("Choose a .story.azluadata file inside Assets.");
    const auto relative = fs::u8path(path.substr(8));
    if (relative.filename().u8string().size()<=std::string_view(assetExtension).size())
        throw EditRejection("Enter a name for the Story Asset.");
    for (const auto& part : relative) {
        const auto name = part.u8string();
        if (name.empty() || name.front()=='.' || name.back()==' ' || name.back()=='.' ||
            name.find_first_of(":*?\"<>|")!=name.npos)
            throw EditRejection("Invalid Story Asset path.");
    }
    return path;
}

// A single scene history entry owns creation, name, selection and all fields.
// Undo detaches the component. The separately indexed file remains in Project.
std::string attach(EditorContext& context, const std::string& asset, const std::string& target) {
    EditTransaction transaction(context);
    auto& scene = transaction.candidate();
    if (target.empty()) {
        scene.createNode({});
        scene.setSelectedNodeName("Story Director");
    } else {
        const auto& nodes = scene.scene().nodes;
        const auto it = std::find_if(nodes.begin(),nodes.end(),[&](const auto& row){ return row.id==target; });
        if (it==nodes.end()) throw EditRejection("Select a GameObject in the current scene.");
        scene.selectNode(static_cast<std::size_t>(it-nodes.begin()));
    }
    const auto node = scene.selectedNode()->id;
    const auto previous = scene.componentData(node,Director::type);
    if (!previous.is_object()) scene.addGameplayComponent(Director::type);
    else if (!previous.value("storyAsset","").empty())
        throw EditRejection("This Story Director already has a Story Asset.");
    scene.setComponentField(Director::type,"storyAsset",asset);
    transaction.commit({});
    return node;
}

Json create(EditorSession& session, EditorContext& context, const Json& args) {
    if (!context.isProject()) throw EditRejection("Open a project to create a Story Asset.");
    auto& source = narrative::source(session);
    if (source.dirty()) throw EditRejection("Save or discard the current story before creating another.");
    const auto path = destination(context.project(),args);
    const auto file = context.project().resolve(path);
    if (asset_creation::occupied(file)) throw EditRejection("That Story Asset name is already in use.");
    const bool attachToScene = args.value("attachToScene",false);
    if (args.contains("node") && !attachToScene) throw EditRejection("A target requires attachToScene.");
    if (context.importing() || session.dropImporting()) throw EditRejection("Finish importing assets first.");
    const auto document = initialStory();
    compileAsset(document);
    fs::create_directories(file.parent_path());
    if (const auto* reason = asset_creation::unavailable(session,path.substr(0,path.rfind('/')+1)))
        throw EditRejection(reason);
    session.contentDirectories().cancelRefresh();
    std::string asset, node;
    auto previous = context.assets();
    source::publishNew(file,source::encode(document,true),[&] {
        try {
            asset = asset_creation::indexSource(context,path);
            if (attachToScene) node = attach(context,asset,args.value("node",""));
            source.openAsset(asset,node);
        } catch (...) {
            context.assets() = std::move(previous);
            throw;
        }
    });
    if (attachToScene) session.selection().requestReveal();
    // Create may come from the Assets menu while the window is closed.
    auto& workspace = session.workspace();
    if (workspace.offered("story-writing")) {
        workspace.setVisible("story-writing",true);
        workspace.requestPanelFocus("story-writing");
    }
    return {{"asset",asset},{"destination",path},{"node",node},{"panelId","story-writing"}};
}

Json open(EditorSession& session, EditorContext& context, const Json& args) {
    if (!context.isProject() || args.contains("node")==args.contains("asset"))
        throw EditRejection("Choose one Story Asset or Story Director.");
    const auto node = args.value("node","");
    auto reference = args.value("asset","");
    if (args.contains("node")) {
        const auto data = context.componentData(node,Director::type);
        if (!data.is_object() || data.value("storyAsset","").empty())
            throw EditRejection("Assign a Story Asset to this Story Director.");
        reference = data.at("storyAsset");
    }
    auto& source = narrative::source(session);
    source.openAsset(reference,node);
    return {{"asset",source.asset()},{"node",source.director()},{"panelId","story-writing"}};
}
} // namespace

void registerAssets(EditorPluginContext& ctx) {
    ctx.setWindowCategory("story-writing", "Narrative");
    // An empty openButtonLabel uses the host's localized "Open in %s" with Story Graph.
    ctx.assets.add(AssetEditorDescriptor{"story","Story Graph","story.open","Story Asset","story.create",
                                         {assetExtension},Director::type,{},"story-writing"});
    const Json path{{"type","string"},{"maxLength",4096}};
    const Json node{{"type","string"},{"maxLength",256}};
    using editor_commands::schema;
    ctx.commands.add({"story.create",1,schema({{"destination",path},{"attachToScene",{{"type","boolean"}}},
                                                {"node",node}}),true,false,true},
        [&session=ctx.session](EditorContext& context,const Json& args){ return create(session,context,args); });
    ctx.commands.add({"story.open",1,schema({{"asset",path},{"node",node}}),false,false,true},
        [&session=ctx.session](EditorContext& context,const Json& args){ return open(session,context,args); });
    ctx.commands.add({"story.scene",1,schema(),false,false,true},
        [&session=ctx.session](EditorContext&,const Json&) {
            auto& source = narrative::source(session);
            source.followScene();
            return source.status();
        });
    ctx.commands.add({"story.attach",1,schema({{"node",node}}),true,false,true},
        [&session=ctx.session](EditorContext& context,const Json& args) {
            auto& source = narrative::source(session);
            if (source.asset().empty()) throw EditRejection("Open a Story Asset before attaching it.");
            const auto asset = source.asset();
            // A file may have been removed or replaced since it was picked.
            // Validate the same disk input as Play before touching the scene.
            loadAsset(context.assets(),asset);
            const auto id = attach(context,asset,args.value("node",""));
            source.openAsset(asset,id);
            session.selection().requestReveal();
            return Json{{"node",id},{"asset",asset}};
        });
    for (bool save : {true,false})
        ctx.commands.add({save ? "story.save" : "story.revert",1,schema(),false,false,true},
            [&session=ctx.session,save](EditorContext&,const Json&) {
                auto& source = narrative::source(session);
                if (save) source.save();
                else source.revert();
                return source.status();
            });
}
} // namespace azurerender::story
