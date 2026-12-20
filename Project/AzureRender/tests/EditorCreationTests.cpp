#include "editor/EditorSession.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "assets/GltfLoader.hpp"
#include <chrono>
#include <iostream>
#include <thread>
using namespace azurerender;
static void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(int argc,char** argv){
    const auto root=std::filesystem::temp_directory_path()/std::filesystem::u8path("azure-creation-中文 路径-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int code=0;
    try {
        require(argc==2,"Project fixture required");
        std::filesystem::copy(argv[1],root,std::filesystem::copy_options::recursive);
        auto context=EditorContext::openProject(root/"project.azureproject");EditorSession session(context);
        auto create=[&](const std::string& preset,const std::string& parent=std::string()) {
            auto result=session.edit("node.create-preset",{{"preset",preset},{"parent",parent}});
            require(bool(result),"Registered creation preset must succeed");return context->selectedNode()->id;
        };
        auto id=create("empty");require(context->selectedNode()->name=="Empty0","Empty gets a readable name");
        require(session.selection().consumeReveal(),"Creation must reveal its selected object in the hierarchy");
        require(context->componentData(id,"azure.rigid-body").is_null(),"Empty must have no implicit collider");
        const auto sourceBefore=context->documentContent();
        require(!session.edit("node.prefab-source",{{"value","made-up-prefab"}}),"Project provenance cannot be forged by editing a text field");
        require(context->documentContent()==sourceBefore,"Invalid provenance preserves the document");
        auto cube=create("cube");require(context->selectedNode()->name=="Cube0"&&context->selectedNode()->visible,"Cube must be named and visible");
        require(!loadGltfAsset(context->assets().resolveReference(context->selectedNode()->resourceId).u8string()).vertices.empty(),"Created geometry must actually load");
        require(context->componentData(cube,"azure.rigid-body").at("shape")=="box","Cube must use box collision");
        create("cube");require(context->selectedNode()->name=="Cube1","Creation allocates unused numbers");
        context->undo();create("cube");require(context->selectedNode()->name=="Cube1","Undo makes the name available again");
        context->setSelectedNodeName("中文立方体");require(context->selectedNode()->id!=cube,"New object retains independent identity");
        auto sphere=create("sphere");require(context->componentData(sphere,"azure.rigid-body").at("shape")=="sphere","Sphere collision fits its shape");
        auto capsule=create("capsule");require(context->componentData(capsule,"azure.rigid-body").at("shape")=="capsule","Capsule collision fits its shape");
        create("torus");require(context->componentData(context->selectedNode()->id,"azure.rigid-body").is_null(),"Torus requires explicit collision fitting");
        create("plane");create("cylinder");create("game-ui");create("light");create("camera");
        const auto parent=create("empty");context->setGizmoTranslation({3,0,0});const auto child=create("cube",parent);
        require(context->selectedNode()->parentId==parent,"Child preset preserves requested hierarchy");
        require(bool(session.edit("node.move",{{"ids",{child}},{"parent",""},{"before",parent}})),"Child can be moved beside its parent");
        const auto moved=std::find_if(context->scene().nodes.begin(),context->scene().nodes.end(),[&](const auto& n){return n.id==child;});
        const auto parentRow=std::find_if(context->scene().nodes.begin(),context->scene().nodes.end(),[&](const auto& n){return n.id==parent;});
        require(moved->parentId.empty()&&moved<parentRow,"Sibling move preserves requested ordering");
        require(bool(session.edit("history.undo")),"Hierarchy move is undoable");
        require(std::find_if(context->scene().nodes.begin(),context->scene().nodes.end(),[&](const auto& n){return n.id==child;})->parentId==parent,"Undo restores the parent");
        const auto before=context->documentContent();const auto history=context->undoCount();
        require(!session.edit("node.move",{{"ids",{cube,parent}},{"parent",child}}),"A mixed valid and cyclic group is rejected atomically");
        require(context->documentContent()==before&&context->undoCount()==history,"Failed group move restores every object and history");
        require(!session.edit("node.reparent",{{"id",parent},{"parent",child}}),"Hierarchy cycles must be rejected");
        require(context->documentContent()==before&&context->undoCount()==history,"Rejected cycle preserves document and history");
        require(bool(session.edit("node.rename",{{"value","子对象"}})),"Rename uses the shared operation");
        require(context->selectedNode()->id==child,"Rename preserves stable identity");
        require(bool(session.edit("node.duplicate")),"Context action duplicates through the service");
        require(context->selectedNode()->id!=child&&context->selectedNode()->parentId==parent,"Duplicate has independent identity and preserves parent");
        require(bool(session.edit("history.undo")),"Duplicate is undoable");
        require(session.selection().consumeReveal(),"Undo requests hierarchy reveal");
        const auto afterUndo=context->documentContent();const auto afterUndoHistory=context->undoCount();
        require(!session.edit("node.create-preset",{{"preset","cube"},{"parent","missing"}}),"Invalid parent is rejected");
        require(context->documentContent()==afterUndo&&context->undoCount()==afterUndoHistory,"Failed creation protects document and history");
        context->save();auto reopened=EditorContext::openProject(root/"project.azureproject");
        require(std::any_of(reopened->scene().nodes.begin(),reopened->scene().nodes.end(),[&](const auto& node){return node.id==child&&node.parentId==parent;}),"Creation hierarchy survives save and reopen");
        const auto source=context->resourceStatuses().back().path;
        const auto wait=[&](const std::string& task){for(unsigned i=0;i<1000;++i){session.pollTasks();for(const auto& item:session.tasks().report())if(item.at("id")==task&&item.at("state")!="running")return item;std::this_thread::sleep_for(std::chrono::milliseconds(5));}throw std::runtime_error("Drop import exceeded its short budget");};
        const auto task=session.edit("asset.import-drop",{{"path",source.u8string()},{"place",true},{"parent",parent},{"position",{0,0,0}}});
        require(bool(task),"External drop enters the registered import task");
        const auto completed=wait(task.value.get<std::string>());
        require(completed.at("state")=="completed","Drop must import and place real geometry");
        require(completed.at("target")==context->project().file.u8string(),"The drop receipt belongs to its submitting project");
        require(context->selectedNode()->parentId==parent,"Hierarchy drop must preserve the captured parent");
        const auto droppedBody=context->componentData(context->selectedNode()->id,"azure.rigid-body");
        require(!droppedBody.is_null()&&droppedBody.at("shape")=="mesh","Dropped model receives collision from its actual geometry");
        const auto nodesBefore=context->scene().nodes.size();
        const auto stale=session.edit("asset.import-drop",{{"path",source.u8string()},{"place",true}});
        require(bool(stale),"Start stale drop fixture");session.edit("node.rename",{{"value","Changed while importing"}});
        require(wait(stale.value.get<std::string>()).at("state")=="failed"&&context->scene().nodes.size()==nodesBefore,"Changed document rejects asynchronous placement");
        const auto cancelled=session.edit("asset.import-drop",{{"path",source.u8string()}});require(bool(cancelled),"Start cancellation fixture");
        const auto beforeCancel=context->documentContent();
        require(!session.edit("project.open",{{"path",context->project().file.u8string()}}),"Switching project waits for its active drop import");
        session.edit("tasks.cancel",{{"id",cancelled.value}});
        require(wait(cancelled.value.get<std::string>()).at("state")=="cancelled"&&context->documentContent()==beforeCancel,"Cancelled drop releases unpublished work");
        require(bool(session.edit("settings.set",{{"name","render.exposure"},{"value",1.25},{"source","project"}})),"Project settings use typed registry writes");
        session.settings().start();
        const auto activeTier = session.settings().get("render.qualityTier");
        const auto activeAa = session.settings().get("render.antiAliasing");
        const auto queueTier = [&](const nlohmann::json& value, const char* source) {
            return bool(session.edit("settings.set", {{"name", "render.qualityTier"}, {"value", value},
                {"source", source}, {"onRestart", true}}));
        };
        require(!queueTier(3, "project") && !queueTier(0, "user-file") && !queueTier(1, "console"),
                "Reject invalid tiers and out-of-scope sources");
        require(!session.edit("settings.set", {{"name", "render.qualityTier"}, {"value", 1}, {"source", "project"}}),
                "Ordinary edits cannot replace startup pipelines");
        require(queueTier(1, "project") && session.edit("settings.set", {{"name", "render.mainLightShadowQuality"},
                {"value", 2}, {"source", "project"}, {"onRestart", true}}), "Stage balanced tier with high shadows");
        const auto queueFilter = [&](int filter) {
            return bool(session.edit("settings.set", {{"name", "render.mainLightShadowFilter"},
                        {"value", filter}, {"source", "project"}, {"onRestart", true}}));
        };
        require(queueFilter(3) && !queueFilter(6), "Reject an invalid filter without losing the pending kernel");
        require(session.settings().get("render.mainLightShadowFilter") == 0, "Current shadow kernel is unchanged");
        require(bool(session.edit("settings.project-save")),"Project settings have a production save operation");
        require(session.settings().get("render.qualityTier") == activeTier &&
                session.settings().get("render.antiAliasing") == activeAa, "Current resources stay in use");
        EditorSession settingsReopened(EditorContext::openProject(root/"project.azureproject"));
        require(settingsReopened.settings().get("render.exposure")==1.25,"Project settings survive reopening");
        settingsReopened.settings().start();
        require(settingsReopened.settings().get("render.qualityTier") == 1 &&
                settingsReopened.settings().get("render.msaaSamples") == 2 &&
                settingsReopened.settings().get("render.mainLightShadowQuality") == 2, "New session resolves the saved tier");
        require(settingsReopened.settings().get("render.mainLightShadowFilter") == 3, "Fixed kernel survives reopen");
        require(bool(settingsReopened.edit("settings.reset", {{"name", "render.mainLightShadowFilter"},
                {"source", "project"}, {"onRestart", true}})), "Restore the default filter");
        require(bool(settingsReopened.edit("settings.reset", {{"name", "render.mainLightShadowQuality"},
                {"source", "project"}, {"onRestart", true}})), "Clear an authored startup override");
        require(bool(settingsReopened.edit("settings.project-save")), "Save cleared shadow preference");
        EditorSession inherited(EditorContext::openProject(root/"project.azureproject"));
        require(inherited.settings().get("render.mainLightShadowFilter") == 0 &&
                inherited.settings().get("render.mainLightShadowQuality") == 1 &&
                inherited.settings().get("render.qualityTier") == 1, "Shadow override follows tier after clearing it");
        require(!session.edit("settings.set",{{"name","editor.camera.flySpeed"},{"value",9.0},{"source","project"}}),"Personal camera preferences cannot leak into a project layer");
        std::cout<<"Real geometry, naming, colliders, hierarchy, rollback and reopen passed\n";
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';code=1;}
    std::filesystem::remove_all(root);return code;
}
