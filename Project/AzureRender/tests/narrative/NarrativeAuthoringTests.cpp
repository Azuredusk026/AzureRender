#include "editor/EditorSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/NarrativePlugin.hpp"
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
        run("story.graph.route",{{"node","play"},{"output","leave"},{"next","play"},{"input","retry"}});
        require(!session.edit("story.graph.route",{{"node","play"},{"output","leave"},
            {"next","play"},{"input","missing"}}),"Missing input accepted");
        const auto report=run("story.check");
        require(report.at("errors")==0 && report.at("reachable")==4,"Custom routes missing from checker");
        const auto& story=source.document();
        story::GraphView view(story,sequence.graph()->catalog());
        const auto& page=view.page(story,view.find("play"));
        const auto& card=page.nodes.at(2);
        require(card.inputs.size()==2 && card.outputs.size()==2 && card.tint.w==1 &&
                card.type=="Gameplay" && card.outputs.back().label=="Leave","Schema graph card");
        const auto connection=view.connect(story.at("nodes"),card.id,card.outputs.back().resource,
                                            card.id,card.inputs.back().resource);
        require(connection.at("input")=="retry" && connection.at("output")=="leave","Pin identity");
        const auto loop=std::find_if(page.edges.begin(),page.edges.end(),[](const auto& e){return e.from==e.to;});
        require(loop!=page.edges.end() && loop->input==2 && loop->feedback,"Wire destination");
        const auto layout=ui::NodeGraphCanvas::layout(page);
        require(layout.nodes.size()==4,"Graph layout");

        const auto beforeDelete=bytes(table);
        run("story.node.delete",{{"node","play"}});
        require(source.document().at("nodes")[1].at("command").at("routes").at("done").at("next")=="end",
                "Bypass preserves the non-recursive exit");
        run("history.undo");
        require(bytes(table)==beforeDelete,"Undo command deletion");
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
        auto file=Json::parse(bytes(catalog));
        auto extra=file.at("value").at("commands")[0];
        extra["id"]="ProjectOnly";
        extra["handler"]="project.handler";
        file["value"]["commands"].push_back(extra);
        std::ofstream(catalog)<<file;
        require(!session.edit("story.command.insert",{{"type","GiveItem"},{"node","start"},{"id","other"}}) &&
                bytes(table)==before,"External schema change was overwritten");
        run("story.source.reload");
        require(source.generation()>generation && source.commands().at("ProjectOnly").handler=="project.handler" &&
                !session.edit("history.undo"),"Schema replacement did not retire old history");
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
    fs::remove_all(root);
    std::cout<<"Schema editing, graph pins, cue history, hot reload and chapter reopen passed\n";
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
