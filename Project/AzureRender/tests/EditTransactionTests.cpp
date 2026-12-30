#include "editor/EditorSession.hpp"
#include "editor/commands/EditService.hpp"
#include "editor/commands/EditTransaction.hpp"
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace azurerender;
namespace {
void require(bool value,const char* message) { if(!value)throw std::runtime_error(message); }
EditRequest request(EditService& edits,const std::string& command,nlohmann::json parameters,
                    std::string merge={}) {
    static unsigned sequence=0;
    return {"test-"+std::to_string(++sequence),command,std::move(parameters),edits.version(),std::move(merge)};
}
void pipelineHistory(EditorSession& session) {
    auto& edits = session.edits();
    const auto original = session.context().renderSettings().pipeline;
    RenderPipelineSelection selected{"blackhole", {"sample.shadow-clear"}};
    const auto result = session.edit("render.settings", {{"values", {
        {"pipelineId", selected.pipelineId}, {"featureIds", selected.featureIds}}}});
    require(result.status == EditStatus::Applied && session.context().renderSettings().pipeline == selected,
            "Editing a document pipeline failed");
    require(edits.undo().status == EditStatus::Applied && session.context().renderSettings().pipeline == original,
            "Undo did not restore the original pipeline");
    require(edits.redo().status == EditStatus::Applied && session.context().renderSettings().pipeline == selected,
            "Redo lost the feature selection");
    require(edits.undo().status == EditStatus::Applied, "Pipeline cleanup failed");
}
void rollbackAndHistory(EditorSession& session) {
    auto& edits=session.edits();auto& context=session.context();
    const auto before=context.documentContent();const auto selected=context.selectedNodes();
    const auto dirty=context.dirty();const auto undo=context.undoCount();const auto redo=context.redoCount();
    const auto version=edits.version();
    {
        EditTransaction edit(context);
        const auto& copy = edit.candidate();
        require(copy.consoleMessages().empty(), "A pending edit reported opening the scene");
        require(copy.documentContent() == before && copy.selectedNodes() == selected && copy.dirty() == dirty,
                "Pending edit does not represent the current document");
        require(copy.scenePath() == context.scenePath() && !copy.undoCount() && !copy.redoCount(),
                "Pending edit lost its origin or inherited active history");
    }
    auto result=edits.executeBatch({request(edits,"node.create",{{"id","candidate"}}),
                                   request(edits,"node.create",{{"id","candidate"}})});
    require(result.status==EditStatus::Failed,"A conflicting second operation must fail the transaction");
    require(context.documentContent()==before&&context.selectedNodes()==selected&&context.dirty()==dirty,
            "A failed transaction must retain document, selection and dirty state");
    require(context.undoCount()==undo&&context.redoCount()==redo&&edits.version()==version,
            "A failed transaction must retain history and version");
    result=edits.executeBatch({request(edits,"node.create",{{"id","first"}}),
                              request(edits,"node.rename",{{"value","Batch object"}})});
    require(result.status==EditStatus::Applied&&context.scene().nodes.back().name=="Batch object",
            "A valid transaction must commit the complete candidate");
    require(context.undoCount()==undo+1,"A batch must form exactly one undo unit");
    const auto committed=context.documentContent();
    require(edits.undo().status==EditStatus::Applied&&context.documentContent()==before,
            "One undo must restore the complete batch");
    require(edits.redo().status==EditStatus::Applied&&context.documentContent()==committed,
            "One redo must restore all batch operations");
    const auto old=request(edits,"node.rename",{{"value","outdated"}});
    require(edits.undo().status==EditStatus::Applied,"Undo must remain available");
    require(edits.redo().status==EditStatus::Applied,"Redo must remain available");
    require(edits.execute(old).status==EditStatus::Stale,
            "Undo and redo must invalidate a proposal even when content is restored");
    result=edits.executeBatch({request(edits,"node.rename",{{"value","unsaved"}}),
                              request(edits,"document.save",nlohmann::json::object())});
    require(result.status==EditStatus::Rejected&&context.documentContent()==committed,
            "External side effects must be rejected before a transaction starts");
}
void mergeAndStale(EditorSession& session) {
    auto& edits=session.edits();auto& context=session.context();
    const auto before=context.documentContent();const auto undo=context.undoCount();
    for(int value=1;value<=3;++value) {
        auto result=edits.execute(request(edits,"node.transform",{{"translation",{value,0,0}}},"drag-1"));
        require(result.status==EditStatus::Applied,"Continuous transform edits must apply");
    }
    require(context.undoCount()==undo+1,"A continuous drag must merge into one undo unit");
    require(edits.undo().status==EditStatus::Applied&&context.documentContent()==before,
            "Merged undo must restore the drag start");
    require(edits.redo().status==EditStatus::Applied&&context.selectedNode()->translation[0]==3,
            "Merged redo must restore the drag end");
    const auto proposal=request(edits,"node.rename",{{"value","late"}});
    require(edits.execute(request(edits,"document.save",nlohmann::json::object())).status==EditStatus::Applied,
            "Save must use the production operation");
    require(edits.execute(proposal).status==EditStatus::Stale,"Save must invalidate prior proposals");
    const auto reloadProposal=request(edits,"node.rename",{{"value","late-reload"}});
    require(edits.execute(request(edits,"document.reload",nlohmann::json::object())).status==EditStatus::Applied,
            "Reload must use the production operation");
    require(edits.execute(reloadProposal).status==EditStatus::Stale,"Reload must invalidate prior proposals");
    auto replacement=std::make_shared<EditorContext>(context.scene(),context.scenePath());
    EditorSession other(replacement);
    require(other.edits().execute(request(edits,"node.rename",{{"value","cross-document"}})).status==EditStatus::Stale,
            "A proposal must not apply to a replacement document");
    const auto selectedProposal=request(edits,"node.rename",{{"value","wrong-target"}});
    context.selectNode(1);
    require(edits.execute(selectedProposal).status==EditStatus::Stale,
            "A target selection change must invalidate an implicit-target proposal");
}
void cancelContinuousEdit(EditorSession& session) {
    auto& edits=session.edits();auto& context=session.context();
    require(edits.current("node.rename",{{"value","redo after cancellation"}}).status==EditStatus::Applied,"Prepare redo history");
    require(edits.undo().status==EditStatus::Applied,"Prepare redo checkpoint");
    const auto before=context.documentContent();const auto selected=context.selectedNodes();
    const auto undo=context.undoCount(),redo=context.redoCount();const auto dirty=context.dirty();
    for(int value=8;value<=9;++value)
        require(edits.current("node.transform",{{"translation",{value,0,0}}},"cancel-drag").status==EditStatus::Applied,"Drag updates apply");
    require(context.undoCount()==undo+1,"Drag updates form one history entry");
    const auto proposal=request(edits,"node.rename",{{"value","stale after cancellation"}});
    require(edits.current("history.cancel-edit").status==EditStatus::Applied,"Cancel the active continuous edit");
    require(context.documentContent()==before&&context.selectedNodes()==selected&&context.dirty()==dirty,"Cancel restores document, selection and dirty state");
    require(context.undoCount()==undo&&context.redoCount()==redo,"Cancel restores both history stacks");
    require(edits.execute(proposal).status==EditStatus::Stale,"Cancel invalidates proposals based on the temporary value");
    require(edits.redo().status==EditStatus::Applied&&context.selectedNode()->name=="redo after cancellation","Preserved redo remains executable");
    require(edits.current("node.transform",{{"translation",{12,0,0}}},"finished-drag").status==EditStatus::Applied,"Start a committed drag");
    require(edits.current("history.end-edit").status==EditStatus::Applied,"Finish a drag");
    const auto committed=context.documentContent();
    require(edits.current("history.cancel-edit").status==EditStatus::Applied&&context.documentContent()==committed,"Cancel without an active drag preserves committed edits");
    require(edits.current("node.transform",{{"translation",{13,0,0}}},"stale-drag").status==EditStatus::Applied,"Start a stale drag");
    context.selectNode(context.selectedNodeIndex()==0?1:0);
    const auto staleContent=context.documentContent();const auto staleSelection=context.selectedNodes();
    require(edits.current("history.cancel-edit").status==EditStatus::Rejected,"Reject cancellation after an external selection change");
    require(context.documentContent()==staleContent&&context.selectedNodes()==staleSelection,"Stale cancellation preserves current state");
}

void environmentRoundTrip(EditorSession& session) {
    auto& edits = session.edits();
    auto& context = session.context();
    const auto before = context.documentContent();
    const nlohmann::json values = {{"skyMode",2},{"skyColor",{.125,.25,.5}},
                                  {"skyIntensity",18.5},{"skyRotation",270},{"exposure",-1.25}};
    const nlohmann::json parameters = {{"values",values}};
    require(static_cast<bool>(session.edit("render.settings",parameters)),
            "The production editor operation must accept the reflected environment");
    const auto edited = context.documentContent();
    require(edits.undo().status == EditStatus::Applied && context.documentContent() == before,
            "Environment undo must restore all fields");
    require(edits.redo().status == EditStatus::Applied && context.documentContent() == edited,
            "Environment redo must restore all fields");
    require(edits.undo().status == EditStatus::Applied &&
            edits.execute(request(edits,"render.settings",parameters)).status == EditStatus::Applied &&
            context.documentContent() == edited,
            "Versioned automation must use the same environment transaction");
    const auto metadata = edits.current("render.environment.describe");
    require(metadata.status == EditStatus::Applied && metadata.value.at("renderSettingsVersion") == 20 &&
            metadata.value.at("properties").size() == 5,
            "Five reflected environment fields must be discoverable for RenderSettings v20");
    for (const auto& property : metadata.value.at("properties")) {
        if (property.at("name") == "exposure")
            require(property.at("unit") == "EV" && property.at("minimum") == -8 && property.at("maximum") == 8 &&
                    property.at("default") == 0,"Automation must see exposure units, bounds and defaults");
    }
    const auto version = edits.version();
    const auto undo = context.undoCount();
    for (const auto& invalid : std::vector<nlohmann::json>{
            {{"skyMode",1.5}},{{"skyColor",{0,1}}},{{"skyIntensity",33}},
            {{"skyRotation",-361}},{{"exposure",false}},{{"exposure",8.01}}}) {
        require(!edits.execute(request(edits,"render.settings",{{"values",invalid}})),
                "Invalid reflected environment input must be rejected");
        require(edits.version() == version && context.undoCount() == undo && context.documentContent() == edited,
                "Rejected input must preserve environment state, version and history");
    }
    require(static_cast<bool>(session.edit("document.save")), "Environment save must use the registered command");
    if (context.isProject()) {
        auto reopened = EditorContext::openProject(context.project().file,context.scenePath());
        require(reopened->documentContent() == context.documentContent(),
                "A reopened level must preserve all edited environment fields");
    } else {
        const auto reopened = SceneDocument::load(context.scenePath());
        require(reopened.renderSettings.sky.intensity == 18.5F && reopened.renderSettings.grade.exposureEv == -1.25F &&
                reopened.renderSettings.sky.rotationDegrees == 270.F && reopened.renderSettings.sky.mode == SkyMode::Solid &&
                reopened.renderSettings.sky.color == std::array<float,3>{.125F,.25F,.5F},
                "A reopened scene must preserve environment configuration and exposure");
    }
}
}
int main(int argc,char** argv) {
    if(argc!=2)return 2;
    auto path=std::filesystem::temp_directory_path()/"azure-edit-transaction.azscene";
    const auto projectPath=std::filesystem::temp_directory_path()/"azure-edit-preview-project";
    try {
        auto document=SceneDocument::fromAsset("test.gltf");
        auto context=std::make_shared<EditorContext>(document,path);EditorSession session(context);
        pipelineHistory(session);rollbackAndHistory(session);mergeAndStale(session);cancelContinuousEdit(session);
        environmentRoundTrip(session);
        std::filesystem::remove_all(projectPath);
        std::filesystem::copy(argv[1],projectPath,std::filesystem::copy_options::recursive);
        {
        auto project=EditorContext::openProject(projectPath/"project.azureproject");EditorSession preview(project);
        environmentRoundTrip(preview);
        require(static_cast<bool>(preview.edit("node.select",{{"id","hero"}})),"A project node must be selectable");
        require(static_cast<bool>(preview.edit("animation.preview",{{"state","idle"},{"time",.1}}))&&project->animationPreview(),
                "The registered animation preview must produce a pose");
        require(static_cast<bool>(preview.edit("node.select",{{"index",0}}))&&!project->animationPreview(),
                "Changing selection must release the old node's animation preview");
        require(!preview.edit("project.build.verify") && !preview.edit("project.build.play") &&
                !preview.edit("project.build.cancel"), "Delivery actions require an active job or a matching receipt");
        const auto request = nlohmann::json{{"install",(projectPath/"missing-install").u8string()},
            {"output",(projectPath/"output").u8string()},{"archive",true},{"testLaunch",true}};
        require(!preview.edit("project.build",{{"install","x"},{"output","y"},{"archive","invalid"}}),
                "Archive selection must be a boolean");
        for (auto selection : {nlohmann::json("invalid"), nlohmann::json::array({42}), nlohmann::json::array({"level"})})
            require(!preview.edit("project.build",{{"install","x"},{"output","y"},{"keepExamples",selection}}),
                    "Only an explicit filter accepts a list of public example paths");
        const auto activeBuildNotices = [&] {
            int count = 0;
            for (const auto& entry : preview.feedback().report())
                if (entry.at("source").get<std::string>().find("project.build") == 0) ++count;
            return count;
        };
        require(activeBuildNotices() > 0, "Rejected publication requests must be visible");
        require(!preview.edit("node.select", {{"id", "missing-publication-test-node"}}),
                "Unrelated editor feedback must be available during a retry");
        const auto otherError = preview.lastError();
        auto scoped = request;
        scoped["filterExamples"] = true;
        scoped["keepExamples"] = nlohmann::json::array({"level/game"});
        require(static_cast<bool>(preview.edit("project.build",scoped)),"Build must start asynchronously");
        const auto submitted = preview.buildStatus().options;
        require(submitted.filterExamples && submitted.keepExamples == std::vector<std::string>{"level/game"},
                "The asynchronous builder must retain its own selection");
        require(!otherError.empty() && preview.lastError() == otherError && activeBuildNotices() == 0,
                "A retry must clear only previous delivery notices");
        const auto buildDocument=project->documentContent();
        require(preview.edit("node.create",{{"id","during-build"}}).status==EditStatus::Rejected&&project->documentContent()==buildDocument,
                "Document edits must be rejected during a build");
        require(!preview.edit("project.build",request) && !preview.edit("project.build.play"),
                "The same session must not overlap builds or playtests");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (preview.building() && std::chrono::steady_clock::now() < deadline) {
            preview.pollBuild();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        const auto& failed = preview.buildResult();
        require(!preview.building() && !failed.passed && !failed.cancelled &&
                !failed.receipt.available() && std::filesystem::is_regular_file(failed.logFile) &&
                failed.outputDirectory == std::filesystem::absolute(projectPath/"output"),
                "Failed publication must return the attempted destination and a fresh log");
        require(!preview.edit("project.build.verify") && !preview.edit("project.build.play"),
                "Failed preflight cannot supply a game to verify or play");
        preview.setRecentProjectsPath(projectPath / "recent.json");
        const auto clone = projectPath / "clone";
        std::filesystem::copy(argv[1], clone, std::filesystem::copy_options::recursive);
        require(bool(preview.edit("project.open", {{"path",(clone / "project.azureproject").u8string()}})),
                "Cannot open the second project");
        preview.pollTasks();
        require(preview.context().project().file.parent_path() == clone &&
                preview.context().project().id == project->project().id && preview.buildResult().message.empty() &&
                preview.buildResult().outputDirectory.empty(), "A copied project inherited an unrelated delivery");
        require(activeBuildNotices() == 0, "A copied project inherited the previous delivery's failure");
        }
        std::filesystem::remove_all(projectPath);
        std::filesystem::remove(path);std::cout<<"Edit transaction, complete rollback, history and stale rejection passed\n";
    }catch(const std::exception& error) {
        std::filesystem::remove_all(projectPath);
        std::filesystem::remove(path);std::cerr<<error.what()<<'\n';return 1;
    }
}
