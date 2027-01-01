#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/NarrativePlugin.hpp"
#include "plugins/narrative/preview/SceneStagePreview.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "plugins/narrative/panels/StoryGraphView.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>

namespace {
using namespace azurerender;
namespace fs=std::filesystem;
using Json=nlohmann::json;

void require(bool ok,const char* message) {
    if (!ok) throw std::runtime_error(message);
}

std::string bytes(const fs::path& file) {
    std::ifstream in(file,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

// A project-specific codec is independent of legacy sprite bindings.
class ProjectProjection final : public story::IStoryProjection {
public:
    explicit ProjectProjection(const story::StoryDocument& doc) : base_(story::programProjection(doc)) {}
    const narrative::NarrativeProgram* program() const override { return base_->program(); }
    Json sample(const story::StoryDocument& doc,const std::string& id,double time) const override {
        return base_->sample(doc,id,time);
    }
    const story::TimelineCodec* tracks() const override {
        static const story::TimelineCodec markers{
            [](const std::string& lane) {
                if (lane!="marks") throw std::invalid_argument("Unknown project track");
                return std::string{"position"};
            },
            [](const Json& node,const std::string&,const std::string& position) {
                auto keys=Json::array();
                for (const auto& cue : node.value("cues",Json::array()))
                    if (cue.at("type")=="Shot" && cue.at("params").at("shot")==position)
                        keys.push_back({{"marker",cue.at("id")},{"position",position},{"time",cue.at("time")}});
                return keys;
            },
            [](Json& node,const std::string&,const std::string& position,Json keys) {
                auto cues=Json::array();
                for (const auto& cue : node.value("cues",Json::array()))
                    if (cue.at("type")!="Shot" || cue.at("params").at("shot")!=position) cues.push_back(cue);
                for (const auto& key : keys) {
                    require(key.size()==3 && key.at("position")==position,"Invalid marker");
                    cues.push_back({{"type","Shot"},{"id",key.at("marker")},{"time",key.at("time")},
                                    {"params",{{"shot",position}}}});
                }
                std::stable_sort(cues.begin(),cues.end(),[](const Json& a,const Json& b) {
                    return a.at("time")<b.at("time");
                });
                node["cues"]=std::move(cues);
            }
        };
        return &markers;
    }
private:
    std::shared_ptr<const story::IStoryProjection> base_;
};

class ProjectView final : public narrative::IStageView, public narrative::IStageAdapter {
public:
    const narrative::IStageAdapter& adapter() const override { return *this; }
    void validate(const narrative::StageAction& action) const override {
        if (action.handler=="stage.transform" && action.parameters.at("x")>2)
            throw std::invalid_argument("Project travel limit exceeded");
    }
    void apply(const narrative::StageSample&) override {
        throw std::logic_error("Editor must not play live events");
    }
    narrative::ViewFrame capture(const narrative::StageSample& sample,const story::StoryDocument&) override {
        require(!sample.activation,"Live activation in preview");
        narrative::ViewFrame frame;
        frame.camera="custom-"+std::to_string(sample.actions.size());
        return frame;
    }
};

void projectStage(const fs::path& root) {
    const auto project=root/"project.azureproject";
    const auto file=root/"assets"/"space.azluadata";
    const auto story=root/"assets"/"shared.azluadata";
    auto config=Json::parse(bytes(project));
    config["startupScene"]="assets:/space.azurelevel";
    std::ofstream(project)<<config;
    auto stage=Json::parse(bytes(file));
    stage["value"]["adapter"]="project";
    std::ofstream(file)<<stage;
    narrative::EditorStageBindings views;
    views.add("project",[](const auto&,const auto&,const auto&) {return std::make_shared<ProjectView>();},
        [](const Json&,narrative::EditorStageBindings::Layers,narrative::NarrativeProgram::Mode) -> story::StoryStage {
            return {[](const story::StoryDocument& doc) {return std::make_shared<ProjectProjection>(doc);}};
        });
    EditorPluginRegistry catalog;
    narrative::registerPlugin(catalog,std::move(views));
    EditorSession session(EditorContext::openProject(project),std::move(catalog));
    auto& source=narrative::source(session);
    const auto doc=source.document();
    auto& preview=narrative::sequence(session);
    preview.seek({"close",.75});
    const auto before=bytes(story);
    auto shifted=doc;
    shifted["nodes"][1]["cues"][2]["time"]=.9;
    {
        narrative::PreviewDraft drag(session);
        drag.project(shifted,.75);
        require(drag.current() && preview.describe().at("current").at("camera")=="custom-2" &&
                source.document()==doc && bytes(story)==before,"Preview published the in-progress edit");
        auto invalid=shifted;
        invalid.at("nodes")[1]["cues"][0]["params"]["x"]=4;
        bool rejected=false;
        try { drag.project(std::move(invalid),.75); }
        catch (const std::invalid_argument&) { rejected=true; }
        require(rejected && drag.current() && preview.describe().at("current").at("camera")=="custom-2",
                "Rejected drag disturbed the last good preview");
    }
    require(preview.describe().at("current").at("camera")=="custom-3" && preview.cursor().seconds==.75,
            "Discarding a draft changed the accepted frame");
    const auto description=preview.describe();
    require(!preview.layeredTools() && !description.at("nodes").front().contains("tracks") &&
            !description.at("current").contains("preview"),"Project track treated as a sprite lane");
    Json add={{"node","close"},{"lane","marks"},{"action","add"},{"scope","wide"},
              {"key",{{"time",.5},{"marker","extra"}}}};
    {
        narrative::PreviewDraft drag(session);
        drag.project(std::move(shifted),.75);
        if (!session.edit("story.timeline.key",add)) throw std::runtime_error(session.lastError());
        require(!drag.current(),"Published change did not supersede a temporal draft");
    }
    const auto changed=bytes(story);
    require(preview.describe().at("current").at("camera")=="custom-4",
            "A stale preview replaced the committed sample");
    const auto* codec=preview.graph()->projection().tracks();
    const auto line=preview.graph()->node("close");
    require(story::laneKeys(line,"marks","wide",codec).at(0).at("marker")=="extra" &&
            story::laneKeys(line,"marks","detail",codec).at(0).at("marker")=="detail" &&
            Json::parse(changed).at("value").at("nodes").at(1).at("cues").back().at("id")=="extra",
            "Scoped marker did not reach the authoring transaction");
    add["actor"]="other";
    require(!session.edit("story.timeline.key",add) && bytes(story)==changed,"Ambiguous legacy scope accepted");
    require(session.edit("history.undo") && bytes(story)==before &&
            session.edit("history.redo") && bytes(story)==changed &&
            session.edit("history.undo") && bytes(story)==before,"Scoped marker history diverged");
    preview.seek({"close",.75});
    const auto check=[&](const std::string& id) {
        auto result=session.edit(id,id=="story.check" ? Json::object() : Json{{"id","narrative"}});
        if (!result) throw std::runtime_error(session.lastError());
        return result.value;
    };
    const auto good=check("story.check");
    require(good.at("errors")==0 && good==check("diagnostic.provider") &&
            preview.describe().at("current").at("camera")=="custom-3","Custom stage not mounted");
    auto invalid=Json::parse(bytes(story));
    invalid["value"]["nodes"][1]["cues"][0]["params"]["x"]=3;
    std::ofstream(story)<<invalid;
    require(!session.edit("story.source.reload",Json::object()) && source.document()==doc &&
            check("story.check").dump().find("Project travel limit exceeded")!=std::string::npos &&
            preview.describe().at("current").at("camera")=="custom-3","Rejected stage replaced the good document");
    stage["value"]["adapter"]="unregistered";
    std::ofstream(file)<<stage;
    require(check("diagnostic.provider").dump().find("Missing editor stage adapter")!=std::string::npos,
            "Checker silently substituted a stage");
}

void gameplayStage(const fs::path& root) {
    const auto project=root/"project.azureproject";
    const auto binding=root/"assets"/"shop-gameplay.azluadata";
    const auto sourceFile=root/"assets"/"shop.azluadata";
    auto config=Json::parse(bytes(project));
    config["startupScene"]="assets:/shop.azurelevel";
    std::ofstream(project)<<config;
    EditorSession session(EditorContext::openProject(project),narrative::catalog());
    auto& source=narrative::source(session);
    const auto current=source.document();
    const auto before=bytes(sourceFile);
    const auto invoke=[&](const std::string& command,const Json& args=Json::object()) {
        auto result=session.edit(command,args);
        if (!result) throw std::runtime_error(session.lastError());
        return result.value;
    };
    const auto check=invoke("story.check");
    require(check.at("errors")==0 && check.at("reachable")==7 && check.at("warnings")==0,
            "Signal entry or gameplay field not considered by checker");
    const auto refs=invoke("story.variable.references",{{"id","coins"}});
    const auto& coins=refs.at("variables").at("coins");
    require(coins.at("reads")>=2 && coins.at("writes")>=2 &&
            coins.dump().find("shop-gameplay.azluadata")!=std::string::npos,"Missing module field sites");
    const auto initial=Json::parse(bytes(binding));
    const auto epoch=source.generation();
    auto rejectBinding=[&](const char* path,const char* name) {
        auto candidate=initial;
        candidate.at(Json::json_pointer(path))=name;
        std::ofstream(binding)<<candidate;
        require(!session.edit("story.source.reload",Json::object()) && source.generation()==epoch &&
                source.document()==current && bytes(sourceFile)==before,"Invalid manifest became live");
        require(invoke("story.check").at("errors")>0,"Invalid manifest passed static analysis");
    };
    rejectBinding("/value/modules/0/handlers/0","missing");
    rejectBinding("/value/modules/0/node","missing");
    rejectBinding("/value/modules/0/reads/0","missing");
    rejectBinding("/value/signals/1/entry/next","missing");
    rejectBinding("/value/signals/1/entry/input","missing");
    std::ofstream(binding)<<initial;
    invoke("story.source.reload");
    require(invoke("story.check").at("errors")==0 && source.diagnostic().empty(),"Gameplay binding recovery");
}

// All three edge owners must follow the same named continuation. An
// implicit entry cannot silently change the destination's input port.
template<class Edit>
void checkBypass(EditorSession& session, const fs::path& table, const Edit& run) {
    const auto original=bytes(table);
    run("story.node.insert",{{"id","bridge"},{"after","award"},{"text","B"},{"next","play"}});
    run("story.graph.route",{{"node","bridge"},{"next","play"},{"input","retry"}});
    run("story.graph.route",{{"node","award"},{"output","done"},{"next","bridge"},{"input","in"}});
    run("story.graph.route",{{"node","start"},{"next","bridge"},{"input","in"}});
    run("story.node.insert",{{"id","branch"},{"after","play"},{"text","C"}});
    run("story.node.patch",{{"node","branch"},{"field","choiceAdd"},
                            {"value",{{"text","Again"},{"next","bridge"}}}});
    const auto before=bytes(table);
    run("story.node.delete",{{"node","bridge"}});
    const auto after=bytes(table);
    const auto doc=narrative::source(session).document();
    const auto& nodes=doc.at("nodes");
    const auto retry=[](const Json& edge) {
        return edge.at("next")=="play" && edge.at("input")=="retry";
    };
    require(nodes.size()==5 && retry(nodes.at(0)) &&
            retry(nodes.at(1).at("command").at("routes").at("done")) &&
            retry(nodes.at(3).at("choices").front()),"Named input lost while deleting a dialogue");
    require(!session.edit("story.node.delete",{{"node","start"}}) && bytes(table)==after,
            "The implicit start cannot represent a secondary input");
    require(!session.edit("story.node.delete",{{"node","end"}}) && bytes(table)==after,
            "Referenced ending was redirected to a neighbour");
    run("history.undo");
    require(bytes(table)==before,"Undo did not restore all incoming edges");
    run("history.redo");
    require(bytes(table)==after,"Redo did not restore all incoming edges");
    for (int i=0; i<7; ++i) run("history.undo");
    require(bytes(table)==original,"Bypass history diverged");
}

template<class Edit>
void checkGraphEdits(EditorSession& session,const fs::path& table,const Edit& run) {
    auto& source=narrative::source(session);
    const auto saved=bytes(table);
    const auto original=source.document();
    for (const auto* field : {"Branches","branches","routes","ports","choices","output","input","command"})
        require(!session.edit("story.node.patch",{{"node","start"},{"field",field},{"value",Json::array()}}),
                "Accepted raw port or branch structure");
    require(!session.edit("story.node.patch",{{"node","start"},{"field","next"},{"value","start"}}) &&
            !session.edit("story.choice.edit",{{"node","start"},{"index",0},{"action","add"},
                {"value",{{"text","Cycle"},{"next","start"}}}}) && bytes(table)==saved,
            "A legacy line or choice operation bypassed cycle validation");
    const auto add=[&] {
        return Json{{"node","start"},{"index",0},{"generation",source.generation()},{"value",{{"text","Choose"}}}};
    };
    auto forged=add();
    forged["value"]["id"]="inject";
    require(!session.edit("story.graph.add-choice",forged),"Accepted a manual option identity");
    const auto stale=add();
    run("story.graph.add-choice",stale);
    const auto choice=source.editing().at("nodes").front().at("choices").front();
    require(source.pendingRoutes() && source.document()==original && bytes(table)==saved &&
            choice.contains("id") && !choice.contains("next") && !session.edit("story.graph.add-choice",stale),
            "Unwired option escaped its draft or accepted a stale request");
    require(!session.edit("story.node.delete",{{"node","award"}}) && source.pendingRoutes(),
            "An unrelated write discarded a draft");
    run("history.undo");
    require(!source.pendingRoutes() && bytes(table)==saved,"Draft undo changed the source");
    run("history.redo");
    require(source.editing().at("nodes").front().at("choices").front()==choice,"Draft identity changed on redo");
    run("story.graph.route",{{"node","start"},{"choice",0},{"next","play"},{"input","retry"}});
    const auto connected=source.document().at("nodes").front().at("choices").front();
    const auto complete=bytes(table);
    require(connected.at("id")==choice.at("id") && connected.at("input")=="retry" &&
            !source.pendingRoutes() && complete!=saved,"Choice route was not committed");
    const Json edges=Json::array({{{"node","start"},{"choice",0}},{{"node","award"},{"output","done"}}});
    const auto cut=[&]{return Json{{"edges",edges},{"generation",source.generation()}};};
    auto invalid=cut();
    invalid["edges"][1]["output"]="gone";
    require(!session.edit("story.graph.disconnect",invalid) && source.editing()==source.document(),"Partial disconnect");
    run("story.graph.disconnect",cut());
    const auto detached=source.editing();
    require(source.pendingRoutes() && bytes(table)==complete &&
            detached.at("nodes")[1].at("command").at("routes").at("done").empty() &&
            detached.at("nodes")[0].at("choices").front()==choice,"Batch detach lost fields");
    run("history.undo");
    require(!source.pendingRoutes() && bytes(table)==complete,"Batch undo was not atomic");
    run("history.redo");
    run("story.graph.route",{{"node","award"},{"output","done"},{"next","play"},{"input","retry"}});
    require(source.pendingRoutes() && bytes(table)==complete,"Partial reconnect wrote the source");
    run("story.choice.edit",{{"action","remove"},{"node","start"},{"index",0},{"expected",choice}});
    require(!source.pendingRoutes() && source.document().at("nodes")[0].at("choices").empty() &&
            source.document().at("nodes")[1].at("command").at("routes").at("done").at("input")=="retry",
            "Deleting the last unconnected option damaged a command wire");
    for (int i=0;i<5;++i) run("history.undo");
    require(!source.pendingRoutes() && source.document()==original && bytes(table)==saved,"Draft history diverged");
    const Json positions=Json::array({{{"node","start"},{"x",32},{"y",-18}},{{"node","award"},{"x",432},{"y",44}}});
    run("story.graph.arrange",{{"positions",positions},{"generation",source.generation()}});
    require(source.describe().at("positions").size()==2 && bytes(table)==saved,"Arrangement rewrote the story");
    run("history.undo");
    require(source.describe().at("positions").empty(),"Group move undo was not atomic");
    run("story.graph.add-choice",add());
    run("story.graph.discard",{{"generation",source.generation()}});
    require(!source.pendingRoutes() && bytes(table)==saved,"Discard changed saved files");
    run("history.undo");
    require(source.pendingRoutes(),"Discard cannot be undone");
    run("history.undo");
}

void exercise(const fs::path& root) {
    const auto project=root/"project.azureproject";
    const auto table=root/"assets"/"graph.azluadata";
    const auto catalog=root/"assets"/"commands.azluadata";
    const auto original=bytes(table);
    Json current;
    {
        EditorSession session(EditorContext::openProject(project),narrative::catalog());
        const auto run=[&](const std::string& id,const Json& args=Json::object()) {
            auto result=session.edit(id,args);
            if (!result) throw std::runtime_error(id+": "+session.lastError());
            return result.value;
        };
        auto& source=narrative::source(session);
        auto& sequence=narrative::sequence(session);
        const auto calls=run("story.command.list").at("commands");
        require(calls.size()>=3 && source.watching(),"Catalog not mounted");
        // Graph actions use the project's declarations when editing a library
        // set. Switching to a scene director and back must preserve that set.
        const auto beforeDirector=source.document();
        const auto pending=run("story.graph.create",{{"kind","command"},{"type","GiveItem"},
            {"generation",source.generation()},{"x",64},{"y",-23}});
        require(source.pendingRoutes() && source.editing().at("nodes")[1].at("command").at("type")=="GiveItem" &&
                bytes(table)==original,"Context menu ignored the project's command list");
        run("story.graph.discard",{{"generation",pending.at("generation")}});
        const auto director=run("story.create",{{"attachToScene",true}});
        require(run("story.describe").at("asset")==director.at("asset") &&
                source.director()==director.at("node") && bytes(table)==original,
                "Standalone asset replaced a project binding");
        run("history.undo");
        require(run("story.describe").at("asset")=="" && source.document()==beforeDirector &&
                run("story.command.list").at("commands")==calls && bytes(table)==original,
                "Detaching the scene director did not restore the project binding");
        run("story.open",{{"asset",director.at("asset")}});
        require(source.director().empty() && run("story.scene").at("asset")=="" &&
                source.document()==beforeDirector && bytes(table)==original,
                "Follow Scene did not restore the original project table");
        run("story.command.insert",{{"type","GiveItem"},{"node","start"},{"id","award"}});
        auto doc=source.document();
        auto& give=doc["nodes"][1]["command"];
        require(give.at("params").at("amount")==1 && doc.at("nodes")[0].at("next")=="award",
                "Defaults or insertion");
        run("history.undo");
        require(bytes(table)==original,"Undo did not restore exact bytes");
        run("history.redo");
        require(source.document()==doc,"Redo changed the command");
        Json params=give.at("params");
        params.update({{"item","key"},{"amount",8},{"silent",true}});
        Json edit{{"node","award"},{"type","GiveItem"},{"params",params},{"expected",give.at("params")}};
        run("story.command.params",edit);
        require(!session.edit("story.command.params",edit),"Stale edit accepted");
        const auto saved=bytes(table);
        edit["expected"]=params;
        edit["params"]["amount"]=42;
        require(!session.edit("story.command.params",edit) && bytes(table)==saved,"Invalid edit wrote bytes");
        run("story.command.insert",{{"type","PlayMinigame"},{"node","award"},{"id","play"}});
        checkGraphEdits(session,table,run);
        const auto acyclic=bytes(table);
        require(!session.edit("story.graph.route",{{"node","play"},{"output","leave"},{"next","play"},{"input","retry"}}) &&
                !session.edit("story.graph.route",{{"node","play"},{"output","leave"},{"next","start"},{"input","in"}}) &&
                bytes(table)==acyclic,"Accepted a self-loop or indirect cycle");
        require(!session.edit("story.graph.route",{{"node","play"},{"output","leave"},
            {"next","end"},{"input","missing"}}),"Missing input accepted");
        // Existing projects can contain retry arcs. Loading and diagnosing
        // those documents must remain possible even when new cycles are blocked.
        auto imported=source.document();
        imported["nodes"][2]["command"]["routes"]["leave"]={{"next","play"},{"input","retry"}};
        source.write(imported);
        const auto report=run("story.check");
        require(report.at("errors")==0 && report.at("reachable")==4,"Custom routes missing from checker");
        const auto wired=bytes(table);
        auto broken=imported;
        broken["nodes"][1]["command"]["routes"]["done"]={{"next","award"},{"input","in"}};
        source.write(broken);
        const auto problems=run("story.check");
        const auto& issues=problems.at("issues");
        require(problems.at("errors")==1 && std::any_of(issues.begin(),issues.end(),[](const auto& issue){
            return issue.at("code")=="automatic-flow" && issue.at("node")=="award" &&
                   issue.at("field")=="command.routes";
        }),"Automatic command loop did not point to the broken route");
        source.write(imported);
        require(bytes(table)==wired && run("story.check").at("errors")==0,"Reload retained stale flow diagnostic");
        const auto& story=source.document();
        story::GraphView view(story,sequence.graph()->catalog());
        const auto& page=view.page(story,view.find("play"));
        const auto& card=page.nodes.at(2);
        require(card.inputs.size()==2 && card.outputs.size()==2 && card.tint.w==1 &&
                card.type=="Gameplay" && card.outputs.back().label=="Leave","Schema graph card");
        const auto connection=view.connect(story.at("nodes"),card.id,card.outputs.back().resource,
                                            card.id,card.inputs.back().resource);
        require(connection.at("input")=="retry" && connection.at("output")=="leave","Pin identity");
        require(view.inputCount()==5 && view.firstInput(card.id)==2 &&
                view.inputAt(3).node==card.id && view.inputAt(3).port==1 &&
                view.inputAt(4).node==view.find("end"),"Schema input addresses");
        require(view.connect(story.at("nodes"),card.id,card.outputs.back().resource+1,card.id,1).empty() &&
                view.connect(story.at("nodes"),card.id,card.outputs.back().resource,card.id,3).empty(),
                "Connection outside schema");
        const auto loop=std::find_if(page.edges.begin(),page.edges.end(),[](const auto& e){return e.from==e.to;});
        require(loop!=page.edges.end() && loop->input==2 && loop->feedback,"Wire destination");
        const auto layout=ui::NodeGraphCanvas::layout(page);
        require(layout.nodes.size()==4,"Graph layout");
        const auto& retryWire=layout.edges.at(static_cast<std::size_t>(loop-page.edges.begin()));
        const auto& mini=layout.nodes.at(2);
        require(retryWire.pinReturn && retryWire.from.x==mini.max.x && retryWire.to.x==mini.min.x &&
                retryWire.from.y==retryWire.to.y && retryWire.at(.5F).y<mini.min.y,"Retry must use both named pins");

        const auto beforeDelete=bytes(table);
        run("story.node.delete",{{"node","play"}});
        require(source.document().at("nodes")[1].at("command").at("routes").at("done").at("next")=="end",
                "Bypass preserves the non-recursive exit");
        run("history.undo");
        require(bytes(table)==beforeDelete,"Undo command deletion");
        checkBypass(session,table,run);
        const Json cue{{"id","event"},{"time",.25},{"type","ModifyStat"},{"params",{{"stat","score"},{"delta",3.5}}}};
        Json add{{"node","start"},{"action","add"},{"lane","cue:ModifyStat"},{"key",cue}};
        run("story.timeline.key",add);
        require(!session.edit("story.timeline.key",add),"Duplicate cue id");
        Json move{{"node","start"},{"action","move"},{"lane","cue:ModifyStat"},
                  {"index",0},{"expected",cue},{"time",2.}};
        run("story.timeline.key",move);
        require(!session.edit("story.timeline.key",move) && sequence.nodes().front().duration==2.,
                "Drag conflict or source duration");
        run("history.undo");
        require(source.document().at("nodes")[0].at("cues")[0]==cue,"Key undo");
        run("history.redo");
        current=source.document();
        const auto before=bytes(table);
        const auto generation=source.generation();
        const auto observed=session.edits().version();
        const bool watching=source.watching();
        auto file=Json::parse(bytes(catalog));
        auto extra=file.at("value").at("commands")[0];
        extra["id"]="ProjectOnly";
        extra["handler"]="project.handler";
        file["value"]["commands"].push_back(extra);
        std::ofstream(catalog)<<file;
        // A Project rescan changes the index before the source watcher has
        // validated two identical reads. The view must keep its live graph.
        const auto probes=source.status().at("checks");
        session.context().assets().refresh();
        session.context().notifyAssetVersionChanged();
        source.bindView(root/"assets"/"board.azure2d");
        require(source.generation()==generation && source.status().at("checks")==probes &&
                source.document()==current,"Project rescan bypassed source validation");
        require(!session.edit("story.command.insert",{{"type","GiveItem"},{"node","start"},{"id","other"}}) &&
                bytes(table)==before,"External schema change was overwritten");
        run("story.source.reload");
        require(source.generation()>generation && source.commands().at("ProjectOnly").handler=="project.handler" &&
                !session.edit("history.undo"),"Schema replacement did not retire old history");
        // A file replacement can occur between reading a version and sending
        // a command. Observations still report the newly accepted document.
        const auto published=session.edits().version();
        const auto stale=session.edits().execute({"obsolete","story.source.watch",{{"enabled",!watching}},observed,{}});
        require(stale.status==EditStatus::Stale && source.watching()==watching,"Replayed an edit after hot reload");
        Json workspaceObservation=Json::object();
        session.plugins().observe(workspaceObservation);
        require(workspaceObservation.at("storySource")==source.status() && session.edits().version()==published,
                "Observation missed the new source or mutated the document");
        const auto good=source.generation();
        file["value"]["commands"][0]["parameters"][1]["maximum"]=2;
        std::ofstream(catalog)<<file;
        require(!session.edit("story.source.reload") && source.generation()==good &&
                source.document()==current && run("story.check").at("errors")>0,"Invalid schema was published");
        file["value"]["commands"][0]["parameters"][1]["maximum"]=9;
        std::ofstream(catalog)<<file;
        run("story.source.reload");
        require(run("story.check").at("errors")==0 && source.diagnostic().empty(),"Failed to recover schema");
        run("story.source.split");
        require(run("story.describe").at("modules").size()==1,"Modular split");
    }
    EditorSession reopened(EditorContext::openProject(project),narrative::catalog());
    auto& source=narrative::source(reopened);
    auto merged=source.document();
    require(merged.at("nodes")==current.at("nodes") && source.commands().at("ProjectOnly").id=="ProjectOnly",
            "Module or schema lost after reopen");
}
} // namespace

int main(int argc,char** argv) try {
    require(argc==2,"Expected the minimal narrative project");
    const auto root=fs::temp_directory_path()/fs::u8path(std::string(u8"叙事指令-")+newDocumentIdentity());
    fs::copy(fs::u8path(argv[1]),root,fs::copy_options::recursive);
    exercise(root);
    projectStage(root);
    gameplayStage(root);
    fs::remove_all(root);
    std::cout<<"Schema editing, graph pins, cue history, hot reload and chapter reopen passed\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
