#include "editor/EditorSession.hpp"
#include "editor/projects/ProjectOpenService.hpp"
#include "render/RenderContext.hpp"

#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>

using namespace azurerender;
using Json=nlohmann::json;

static void expect(bool success,const char* reason) {
    if(!success) throw std::runtime_error(reason);
}

int main() {
    const auto root=std::filesystem::temp_directory_path()/
        ("azure-study-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        std::filesystem::create_directories(root);
        const auto folder=root/"project";
        ProjectOpenService projects(root/"recent.json");
        auto first=projects.create("scene",folder,"Lighting");
        const auto file=first->project().file;
        {
            EditorSession ordinary(first);
            expect(!ordinary.study().enabled(),"Ordinary projects have no study");
            expect(!ordinary.edit("npr.preview",{{"path",0}}),"An ordinary scene cannot switch bindings");
        }
        const auto second=folder/"assets"/"additional.azurelevel";
        std::filesystem::copy_file(first->scenePath(),second);
        Json scene={{"file","assets:/startup.azurelevel"},{"label","First"},{"camera","camera"},
            {"subject","surface"},{"clip",0},{"seconds",2.0},{"initialTime",0.25},{"animate",true}};
        auto detail=scene;
        detail["file"]="assets:/additional.azurelevel";
        detail["label"]="Second";
        detail["animate"]=false;
        const auto manifest=folder/"npr-study.json";
        const auto write=[&](const Json& scenes,int version=1) {
            std::ofstream output(manifest);
            output << Json{{"schemaVersion",version},{"preload",true},{"resolution",{1600,900}},{"scenes",scenes}};
        };
        write(Json::array({scene,detail}));
        {
            EditorSession session(EditorContext::openProject(file));
            auto& study=session.study();
            expect(study.active() && study.scenes().size()==2 && !study.frozen(),"Initial scene");
            expect(study.renderWidth()==1600 && study.renderHeight()==900,"Fixed render extent");
            expect(session.documents().size()==2 && !session.documents().find(second).empty(),"Study tabs ready before first frame");
            const auto& other=session.documents().at(session.documents().find(second)).context;
            expect(&other->assets()!=&session.context().assets(),"Independent asset databases");
            expect(!other->dirty() && !session.context().dirty(),"Preload does not modify either document");
            const auto before=session.edits().version();
            expect(!session.edit("npr.preview",{{"path",2}}),"Device capability is required");
            expect(!session.edit("npr.preview",{{"path",1},{"time",-2}}) && study.path()==0,
                   "Invalid compound change is atomic");
            expect(!session.edit("npr.preview",{{"time",2.0}}),"Loop endpoint is exclusive");
            expect(!session.edit("npr.preview",{{"layer",7}}),"Invalid layer");
            expect(!session.edit("npr.preview",{{"path",4294967296ULL}}),"Reject wrapped path");
            expect(!session.edit("npr.preview",{{"layer",4294967297ULL}}),"Reject wrapped layer");
            expect(!session.edit("npr.preview",{{"other",1}}),"Unknown preview field");
            expect(bool(session.edit("npr.preview",{{"path",1},{"frozen",true},{"strength",0.5}})),"Valid preview");
            study.advance(.5);
            expect(std::abs(study.time()-.25)<1.e-9 && session.edits().version()==before,"Frozen pose is transient");
            expect(bool(session.edit("npr.preview",{{"frozen",false}})),"Resume");
            study.advance(2.125);
            expect(std::abs(study.time()-.375)<1.e-9,"Elapsed time wraps");
            std::vector<NodeAnimationFrame> frames;
            study.pose(frames);study.pose(frames);
            expect(frames.size()==1 && frames.front().node=="surface" && frames.front().time==study.time(),"Unique pose");
            auto settings=session.viewScene().renderSettings;
            settings.pipeline=RenderPipelineSelection{"character.npr",{}};
            rhi::LocalReadReport report{};
            study.apply(settings,report);
            expect(settings.renderPath==RenderSettings::RenderPath::Subpasses && study.gpu().frames==0,
                   "No GPU timing before submission");
            report.complete.serial=1;
            report.complete.path=rhi::LocalReadPath::Sampled;
            report.recorded=1;study.apply(settings,report);
            expect(!study.cpu().frames,"Do not mix completions from a different path");
            report.complete.serial=report.recorded=2;
            report.complete.path=rhi::LocalReadPath::Subpass;
            study.apply(settings,report);study.apply(settings,report);
            expect(study.cpu().frames==1 && !study.gpu().frames,"Deduplicate unavailable timestamp");
            report.frame={2,rhi::LocalReadPath::Subpass,9.5};
            study.apply(settings,report);
            study.apply(settings,report);
            expect(study.frameGpu().frames==1 && study.frameGpu().median==9.5 && !study.gpu().frames,
                   "Whole-frame sample is independent and counted once");
            report.recorded=3;
            report.frame={3,rhi::LocalReadPath::Dynamic,18.0};
            study.apply(settings,report);
            expect(study.frameGpu().frames==1,"Drop mismatched whole-frame samples");
            expect(bool(session.edit("npr.preview",{{"layer",3},{"clean",false}})),"Set a diagnostic layer");
            report.frame={3,rhi::LocalReadPath::Subpass,12.0};
            study.apply(settings,report);
            expect(!study.frameGpu().frames && !study.cleanView(),"Discard timestamps from before a layer change");
            study.apply(settings, report, RenderSettings::RenderPath::Traditional);
            report.complete.serial = report.recorded = 4;
            report.complete.path = rhi::LocalReadPath::Sampled;
            report.frame = {4, rhi::LocalReadPath::Sampled, 7.25};
            study.apply(settings, report, RenderSettings::RenderPath::Traditional);
            expect(study.frameGpu().median == 7.25 && study.cpu().frames == 1 &&
                   study.describe()["path"] == 0 && study.describe()["basePath"] == 1,
                   "Count the effective preview path without replacing the project selection");
            study.apply(settings, report);
            expect(study.describe()["path"] == 1 && !study.cpu().frames && !study.frameGpu().frames,
                   "Restoring project values starts a separate measurement window");
            expect(bool(session.edit("document.open",{{"path",detail["file"]}})),"Open detail scene");
            session.pollTasks();
            expect(study.index()==1 && study.frozen() && study.path()==0,"New shot restores declared defaults");
            expect(study.cleanView() && study.switchMs()==0 && !study.cpu().frames && !study.gpu().frames && !study.frameGpu().frames,"New scene clears measurements");
            expect(!session.context().dirty(),"Preview does not dirty scene");
            expect(bool(session.edit("document.save")),"Save");
            EditorSession reopened(EditorContext::openProject(file));
            expect(reopened.study().index()==0 && !reopened.study().frozen(),"Reopen startup scene");
        }
        auto rejects=[&](const Json& scenes,int version=1) {
            write(scenes,version);
            bool failed=false;
            try {EditorSession candidate(EditorContext::openProject(file));}
            catch(const std::exception&) {failed=true;}
            expect(failed,"Invalid study must be rejected");
        };
        rejects(Json::array({scene}),2);
        rejects(Json::array({scene,scene}));
        rejects(Json::array());
        scene["file"]="assets:/../other.azurelevel";
        rejects(Json::array({scene}));
        std::filesystem::remove_all(root);
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<" in "<<root<<"\n";
        return 1;
    }
}
