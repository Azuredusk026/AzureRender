#include "plugins/narrative/NarrativePlugin.hpp"
#include "editor/EditorSession.hpp"
#include "editor/EditorWorkspace.hpp"
#include "editor/projects/ProjectOpenService.hpp"
#include "editor/projects/ProjectCenterController.hpp"
#include "editor/projects/ProjectTemplateCatalog.hpp"
#include "runtime/ProjectReferenceViews.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
#include <iterator>
using namespace azurerender;
namespace {
void checkTemplates(ProjectOpenService& projects, const std::filesystem::path& root) {
    using Json = nlohmann::json;
    namespace fs = std::filesystem;
    fs::create_directories(root);
    const auto require = [](bool condition, const char* message) {
        if (!condition) throw std::runtime_error(message);
    };
    const auto& catalog = ProjectTemplateCatalog::current();
    const auto& entry = catalog.require("visual-novel");
    require(catalog.diagnostic().empty() && entry.kind == ProjectTemplate::Kind::Directory,
            "Missing resource-backed project template");
    const auto load = [](const fs::path& path) { std::ifstream file(path); return Json::parse(file); };
    const auto guide = [](const fs::path& path) {
        std::ifstream input(path / "GAME-GUIDE.md", std::ios::binary);
        if (!input) throw std::runtime_error("Project template did not retain its player guide");
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    const auto origin = load(entry.directory / "project.azureproject");
    const auto story = fs::path("assets/story.azluadata");
    const auto initial = load(entry.directory / story);
    {
        const auto& reader = catalog.require("after-rain");
        const auto copy = projects.create(reader.id, root / "radio", "雨线");
        require(guide(root / "radio") == guide(reader.directory), "Reader player guide differs from its template");
        EditorSession radio(copy, narrative::catalog());
        auto bound = radio.edit("story.describe");
        require(bound && bound.value.at("bound").get<bool>() &&
                bound.value.at("document").at("player").at("pageSize") == 6 &&
                fs::is_regular_file(root / "radio/assets/lin.png") &&
                fs::is_regular_file(root / "radio/assets/bearing.wav") &&
                copy->project().id != load(reader.directory / "project.azureproject").at("id"),
                "A reader template must include its presentation assets and open for editing");
    }
    {
        const auto& sample = catalog.require("narrative");
        const auto folder = root / "narrative";
        const auto original = load(sample.directory / "project.azureproject");
        const auto project = projects.create(sample.id, folder, "互动叙事");
        const auto copy = load(project->project().file);
        require(copy.at("id") != original.at("id") && copy.at("plugins") == original.at("plugins") &&
                copy.at("runtime") == original.at("runtime") && guide(folder) == guide(sample.directory) &&
                !fs::exists(folder / "shop.azureproject"), "Template lost its plugin or copied a second project");
        EditorSession session(project, narrative::catalog());
        const auto commands = session.edit("story.command.list");
        const auto report = session.edit("story.check");
        require(commands && commands.value == load(sample.directory / "assets/commands.azluadata").at("value") &&
                report && report.value.at("errors") == 0 && report.value.at("reachable") == 2,
                "Created story cannot resolve its stage, script callbacks or commands");
    }
    const auto created = projects.create(entry.id, root / "first-story", "新故事");
    const auto second = projects.create(entry.id, root / "second-story", "Another story");
    require(created->project().id != second->project().id && created->project().id != origin.at("id") &&
            created->project().name == "新故事" && created->project().startupScene == origin.at("startupScene"),
            "Copies must have independent save identities and preserve their template's startup level");
    require(load(root / "first-story/config/engine-settings.json") == load(entry.directory / "config/engine-settings.json"),
            "Project settings must survive creation");
    require(!fs::exists(root / "first-story/tests") && !fs::exists(root / "first-story/README.md"),
            "Sample tests and documentation do not belong to an authored project");
    const auto sourceGuide = guide(entry.directory);
    require(!sourceGuide.empty() && guide(root / "first-story") == sourceGuide, "Missing project player guide");
    { std::ofstream output(root / "first-story/GAME-GUIDE.md"); output << "Revised guide"; }
    require(guide(root / "second-story") == sourceGuide && guide(entry.directory) == sourceGuide,
            "Editing a guide must not change another project or its template");
    EditorSession session(created, narrative::catalog());
    session.setRecentProjectsPath(root / "recent-templates.json");
    session.settings().start();
    auto templates = session.edit("project.templates");
    require(templates && templates.value == catalog.describe() && templates.value == projects.templates(),
            "The command registry and both pickers require one catalog");
    auto bound = session.edit("story.describe");
    require(bound && bound.value.at("bound").get<bool>() && bound.value.at("document") == initial.at("value"),
            "A new project must be immediately editable");
    const auto name = initial.at("value").at("start");
    require(bool(session.edit("story.node.patch", {{"node",name},{"field","text"},{"value","第一次改写"}})),
            "Cannot edit a newly created project");
    const auto changed = load(root / "first-story" / story);
    require(changed != initial && load(root / "second-story" / story) == initial && load(entry.directory / story) == initial,
            "An edit escaped the new project");
    require(bool(session.edit("document.save")) && !created->dirty() && created->canUndo(),
            "Refreshing the level index must preserve story history");
    require(bool(session.edit("history.undo")) && load(root / "first-story" / story) == initial &&
            bool(session.edit("document.save")) && created->canRedo() &&
            bool(session.edit("history.redo")) && load(root / "first-story" / story) == changed,
            "Template edits must undo and redo across level saves");

    const auto switchTo = [&](const Project& next) {
        require(bool(session.edit("project.open", {{"path", next.file.u8string()}})), "Cannot schedule project open");
        session.pollTasks();
        require(session.context().project().id == next.id, "Open rejected the project's startup configuration");
    };
    const std::string bloom = "render.bloomPyramidLevels";
    const auto active = session.settings().get(bloom);
    switchTo(second->project());
    require(!session.context().canUndo() && session.settings().get(bloom) == active,
            "Switching identical templates must isolate edits and preserve live pipelines");
    const auto settingsPath = root / "first-story/config/engine-settings.json";
    const auto options = load(settingsPath);
    std::ofstream(settingsPath) << Json{{"schemaVersion", 1}, {"values", Json{{bloom, 2}}}};
    switchTo(created->project());
    require(session.settings().get(bloom) == active && session.settings().describe().at(bloom).at("pending") == 2,
            "Destination project must stage its own bloom configuration");
    std::ofstream(settingsPath) << options;

    int polls = 0;
    bool cancelled = false;
    try { projects.create(entry.id, root / "cancel-story", "Cancel", [&] { return ++polls == 2; }); }
    catch (const std::runtime_error&) { cancelled = true; }
    require(cancelled && polls == 2 && !fs::exists(root / "cancel-story"), "Cancelled template was committed");

    const auto badInstallation = root / "invalid-installation";
    const auto registry = badInstallation / "examples/project-templates.json";
    fs::create_directories(registry.parent_path());
    const auto good = load(entry.directory.parent_path() / "project-templates.json");
    for (const auto* id : {"../outside", "game", "", "unavailable", "C:/input"}) {
        auto invalid = good;
        invalid["templates"][0]["id"] = id;
        { std::ofstream file(registry); file << invalid.dump(); }
        const ProjectTemplateCatalog damaged({badInstallation, entry.directory.parent_path().parent_path()});
        require(damaged.entries().size() == 2 && !damaged.diagnostic().empty() &&
                damaged.require("scene").kind == ProjectTemplate::Kind::Scene,
                "Invalid catalog must preserve built-ins and avoid fallback to development assets");
    }
}
} // namespace

int main() {
    const auto root=std::filesystem::temp_directory_path()/
        ("azure-project-flow-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    try {
        auto require=[](bool condition,const char* message){if(!condition)throw std::runtime_error(message);};
        ProjectOpenService projects(root/"recent.json");
        checkTemplates(projects, root / "catalog");
        const auto first=projects.create("scene",root/"中文项目","中文项目");
        const auto second=projects.create("scene",root/"second","Second");
        require(first->isProject()&&second->isProject(),"Templates must open as independent projects");
        {
            EditorSession authored(first);
            const auto owner=first->selectedNode()->id;
            require(static_cast<bool>(authored.edit("component.add",{{"type","azure.rigid-body"}})),"Template permits physics authoring");
            require(static_cast<bool>(authored.edit("component.fields",{{"type","azure.rigid-body"},{"values",{{"kinematic",true},{"radius",.7}}}})),"Template accepts reusable physics parameters");
            require(static_cast<bool>(authored.edit("document.save")),"Template saves authored content");
            const auto reopened=EditorContext::openProject(first->project().file);
            const auto body=reopened->componentData(owner,"azure.rigid-body");
            require(body.is_object()&&body.at("kinematic")==true&&std::abs(body.at("radius").get<double>()-.7)<1e-6,"Registered component fields survive template save and reopen");
        }
        bool rejected=false;
        try{projects.create("scene",root/"second","Duplicate");}catch(const std::exception&){rejected=true;}
        require(rejected,"Occupied destination must be rejected");
        rejected=false;
        try{projects.create("missing",root/"invalid","Invalid");}catch(const std::exception&){rejected=true;}
        require(rejected&&!std::filesystem::exists(root/"invalid"),"Invalid template must leave no output");
        rejected=false;
        try{projects.create("scene",root/"cancelled","Cancelled",[]{return true;});}catch(const std::exception&){rejected=true;}
        require(rejected&&!std::filesystem::exists(root/"cancelled"),"Cancelled creation must leave no output");
        int polls=0;rejected=false;
        try{projects.create("scene",root/"late-cancelled","Cancelled",[&]{return ++polls==2;});}catch(const std::exception&){rejected=true;}
        require(rejected&&!std::filesystem::exists(root/"late-cancelled"),"Cancellation after validation must reclaim outputs");
        for(const auto& entry:std::filesystem::directory_iterator(root))require(entry.path().filename().u8string().rfind(".azure-project-",0)!=0,"Temporary project must be reclaimed");
        projects.remember(first->project());projects.remember(second->project());
        {
            ProjectCenterController center(root/"recent.json");
            const auto cached=center.recent();
            const auto source=std::filesystem::u8path(cached.at(0).at("path").get<std::string>());
            const auto moved=source.parent_path()/"temporarily-moved.azureproject";
            std::filesystem::rename(source,moved);
            require(center.recent()==cached,"Drawing recent projects reads a stable snapshot without disk probes");
            center.refreshRecent();
            require(!center.recent().at(0).at("available").get<bool>(),"Explicit refresh diagnoses moved projects");
            std::filesystem::rename(moved,source);
            center.forget(source.u8string());
            require(center.recent().size()==1&&std::filesystem::exists(source),"Forgetting history preserves project content");
            projects.remember(second->project());
        }
        ProjectOpenService restored(root/"recent.json");
        require(restored.recent().size()==2,"Recent projects must survive restart");
        std::filesystem::remove(second->project().file);
        require(!restored.recent()[0].at("available").get<bool>(),"Missing recent project must remain recoverable");
        std::filesystem::remove_all(root/"second");Project::create(root/"second","Second");
        const auto profileProject=Project::load(root/"second/project.azureproject");
        ReferenceCameraView profileView;
        profileView.extent={128,128};
        profileView.produceSceneDepth=true;
        profileView.produceSceneVisibilityInputs=true;
        profileView.objectVisibility.emplace();
        ProjectReferenceViews profileConfiguration;
        profileConfiguration.views.emplace("objects",profileView);
        profileConfiguration.objectVisibilityArithmetic=ScreenObjectVisibilityArithmetic::ProfileV1;
        const auto profilePath=projectReferenceVisibilityProfilePath(profileProject);
        std::filesystem::create_directories(profilePath.parent_path());
        const auto writeProfile=[&](char code){
            std::ofstream sidecar(profilePath,std::ios::binary|std::ios::trunc);
            sidecar<<std::string(kScreenObjectVisibilityProfileBytes,code);
            require(static_cast<bool>(sidecar),"Write editor profile fixture");
        };
        writeProfile('\x55');
        saveProjectReferenceViews(profileProject,profileConfiguration);
        EditorSession session(first);session.setRecentProjectsPath(root/"session-recent.json");
        require(!session.referenceViews().objectVisibilityProfile,"Editor starts with the source project's device arithmetic");
        require(static_cast<bool>(session.edit("node.rename",{{"value","Unsaved"}})),"Edit before switching");
        const auto identity=session.context().documentVersion().documentId;
        require(static_cast<bool>(session.edit("project.open",{{"path",(root/"second/project.azureproject").u8string()}})),"Open must enter document protection");
        session.pollTasks();
        require(session.context().documentVersion().documentId==identity,"Dirty project must await decision");
        session.edit("document.decision",{{"value","cancel"}});session.pollTasks();
        require(session.context().dirty()&&session.context().documentVersion().documentId==identity,"Cancel must preserve document");
        session.edit("project.open",{{"path",(root/"second/project.azureproject").u8string()}});
        session.edit("document.decision",{{"value","save"}});session.pollTasks();
        require(session.context().project().name=="Second"&&!session.context().canUndo(),"Switch must isolate history");
        const auto appliedProfile=session.referenceViews().objectVisibilityProfile;
        require(appliedProfile&&appliedProfile->reciprocalCorrections.front()==0x55555555u,"Switch applies the destination profile");
        require(EditorContext::openProject(first->project().file)->scene().nodes.front().name=="Unsaved","Save decision must persist source");
        require(!session.edit("project.open",{{"path",(root/"missing.azureproject").u8string()}}),"Failed open must preserve active project");
        require(session.context().project().name=="Second","Failure must preserve active project");
        writeProfile('\x03');
        require(!session.execute(EditorCommand::Play)&&session.referenceViews().objectVisibilityProfile==appliedProfile,
            "Invalid play configuration preserves the current render profile");
        writeProfile('\x56');
        require(session.execute(EditorCommand::Play)&&session.referenceViews().objectVisibilityProfile
            &&session.referenceViews().objectVisibilityProfile->reciprocalCorrections.front()==0x56565656u,
            "Play refreshes and shares the installed project profile");
        require(session.execute(EditorCommand::Stop),"Stop the editor profile control");
        const auto task=session.edit("project.create",{{"templateId","scene"},{"destination",(root/"async-project").u8string()},{"name","Async"}});
        require(static_cast<bool>(task)&&task.value.contains("task"),"Template creation must return a cancellable task");
        for(int i=0;i<1000&&session.context().project().name!="Async";++i){session.pollTasks();std::this_thread::sleep_for(std::chrono::milliseconds(2));}
        require(session.context().project().name=="Async","Completed template task must activate at a frame boundary");
        require(!session.referenceViews().objectVisibilityProfile,"Switching to device arithmetic releases the project's profile");
        const auto cancel=session.edit("project.create",{{"templateId","scene"},{"destination",(root/"cancel-task").u8string()},{"name","Cancelled"}});
        require(static_cast<bool>(cancel),"Start cancellable creation");
        require(static_cast<bool>(session.edit("tasks.cancel",{{"id",cancel.value.at("task")}})),"Task cancellation uses public operation");
        for(int i=0;i<1000;++i){session.pollTasks();if(session.tasks().report().back().at("state")!="running")break;std::this_thread::sleep_for(std::chrono::milliseconds(2));}
        require(session.tasks().report().back().at("state")=="cancelled"&&!std::filesystem::exists(root/"cancel-task"),"Cancelled task must reclaim its project and preserve active document");
        for(const auto* type:{"scene","game"}){
            EditorSession closing(EditorContext::openProject(first->project().file));
            closing.setClosePolicy("discard");
            require(static_cast<bool>(closing.edit("project.create",{{"templateId",type},{"destination",(root/(std::string("close-")+type)).u8string()},{"name","Closing"}})),"Start independent background creation");
            const auto beforeDrag=closing.context().documentContent();
            if(std::string(type)=="scene"){
                auto begin=closing.edit("viewport.gizmo-begin");require(static_cast<bool>(begin),"Begin a drag while the project task is pending");
                auto matrix=begin.value.at("matrix").get<internal::Matrix4>();matrix[12]+=2;
                require(static_cast<bool>(closing.edit("viewport.gizmo-update",{{"matrix",matrix}})),"Apply an actual transform before closing");
            }
            require(static_cast<bool>(closing.edit("document.close")),"Window close must queue while project creation is active");
            closing.pollTasks();
            require(!closing.gizmo().active(),"Queued close must release a drag that blocks task activation");
            if(std::string(type)=="scene")require(closing.context().documentContent()==beforeDrag,"Window-close lifecycle must cancel and restore the drag");
            for(int i=0;i<1000&&!closing.closeReady();++i){closing.pollTasks();std::this_thread::sleep_for(std::chrono::milliseconds(2));}
            require(closing.closeReady()&&closing.context().project().name=="Closing","Queued close must complete after project activation");
        }
        {
            EditorSession cancelClose(EditorContext::openProject(first->project().file));
            require(static_cast<bool>(cancelClose.edit("node.rename",{{"value","Keep unsaved"}})),"Make close protection necessary");
            require(static_cast<bool>(cancelClose.edit("document.close")),"Dirty close requests a decision");
            require(cancelClose.documentGuard().state()==DocumentActionState::AwaitingDecision,"Dirty close must retain the prompt");
            require(static_cast<bool>(cancelClose.edit("document.decision",{{"value","cancel"}})),"User may cancel closing");
            for(int i=0;i<10;++i)cancelClose.pollTasks();
            require(!cancelClose.closeReady()&&cancelClose.documentGuard().state()==DocumentActionState::Idle&&cancelClose.context().dirty(),"Cancelled close must preserve content and remain cancelled");
            cancelClose.setClosePolicy("discard");
            require(static_cast<bool>(cancelClose.edit("document.close"))&&cancelClose.closeReady(),"A later independent close remains available");
        }
        EditorWorkspace workspace;workspace.registerPanel("custom","Custom");
        workspace.preset("authoring");require(!workspace.visible("capture"),"Authoring should focus content");
        workspace.preset("debugging");require(workspace.visible("gameplay-debug"),"Debugging should expose diagnostics");
        require(workspace.offered("custom") && !workspace.visible("custom"), "Optional tools start closed");
        workspace.setVisible("custom",true);
        workspace.save(root/"layout");EditorWorkspace loaded;loaded.registerPanel("custom","Custom");
        require(loaded.load(root/"layout")&&loaded.snapshot().at("preset")=="debugging"&&loaded.visible("custom"),"Preset and extension must restore");
        rejected=false;try{loaded.preset("unknown");}catch(const std::exception&){rejected=true;}
        require(rejected&&loaded.snapshot().at("preset")=="debugging","Invalid preset must preserve workspace");
        std::filesystem::remove_all(root);return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';std::filesystem::remove_all(root);return 1;}
}
