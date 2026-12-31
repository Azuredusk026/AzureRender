#include "animation/ExpressionPose.hpp"
#include "editor/EditorSession.hpp"
#include "plugins/npr_study/NprStudy.hpp"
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
            EditorPluginRegistry catalog; registerNprStudy(catalog);
            EditorSession ordinary(first,catalog);
            expect(!ordinary.workspace().offered("npr-study") && !ordinary.edit("npr.describe"),"No study contributions");
            expect(!ordinary.projectView().enabled(),"Ordinary projects have no study");
            expect(!ordinary.edit("npr.preview",{{"path",0}}),"An ordinary scene cannot switch bindings");
        }
        EditorPluginRegistry catalog;
        registerNprStudy(catalog);
        auto config=Json::parse(std::ifstream(file));
        config["plugins"]={"npr-study"};
        std::ofstream(file) << config;
        const auto second=folder/"assets"/"additional.azurelevel";
        std::filesystem::copy_file(first->scenePath(),second);
        Json scene={{"file","assets:/startup.azurelevel"},{"label","First"},{"camera","camera"},
            {"subject","surface"},{"clip",0},{"seconds",2.0},{"initialTime",0.25},{"animate",true}};
        auto detail=scene;
        detail["file"]="assets:/additional.azurelevel";
        detail["label"]="Second";
        detail["animate"]=false;
        const auto manifest=folder/"npr-study.json";
        const auto write=[&](const Json& scenes,int version=1,const Json& options={}) {
            std::ofstream output(manifest);
            Json data={{"schemaVersion",version},{"preload",true},{"resolution",{1600,900}},{"scenes",scenes}};
            if (!options.is_null()) data.update(options);
            output << data;
        };
        write(Json::array({scene,detail}));
        {
            EditorSession session(EditorContext::openProject(file),catalog);
            auto& study=dynamic_cast<NprStudy&>(session.projectView());
            expect(study.active() && study.scenes().size()==2 && !study.frozen(),"Initial scene");
            expect(!study.showPoseToggle() && !study.preservePathAcrossScenes() &&
                   !study.compactToolbar() && study.editorChrome()=="standard","Version 1 defaults");
            expect(study.strength()==1.F,"Neutral lighting by default");
            for (unsigned layer=0; layer<6; ++layer) {
                study.preview({{"layer",layer},{"outline",true}});
                expect(study.showsLocalLighting()==(layer==0 || layer==3) &&
                       study.showsCreases()==(layer!=2 && layer!=4) &&
                       study.usesCreaseStrength()==(layer==0 || layer==1 || layer==3),
                       "Stage controls and draft sliders must agree");
            }
            study.preview({{"layer",0},{"outline",false}});
            expect(!study.usesCreaseStrength(),"No strength slider when creases are off");
            study.preview({{"outline",true}});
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
            for(const float strength : {0.F,1.F,1.75F,2.F}) {
                expect(bool(session.edit("npr.preview",{{"strength",strength}})) &&
                       study.strength()==strength,"Full lighting range is available");
                auto settings=session.viewScene().renderSettings;
                settings.pipeline=RenderPipelineSelection{"character.npr",{}};
                study.apply(settings,{});
                expect(settings.localLightStrength==strength,"Lighting reaches render settings");
                validateRenderSettings(settings);
            }
            for(const double invalid : {-.01,2.00000001,3.0})
                expect(!session.edit("npr.preview",{{"strength",invalid},{"path",1}}) &&
                       study.strength()==2.F && study.path()==0,"Invalid lighting leaves the preview intact");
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
            report.complete.width=1600;
            report.complete.height=900;
            study.apply(settings,report);study.apply(settings,report);
            expect(study.cpu().frames==1 && !study.gpu().frames,"Deduplicate unavailable timestamp");
            expect(study.sampleWidth()==1600 && study.sampleHeight()==900 && study.sampleFrames()==1,
                   "Live timing dimensions and frame count include CPU-only reports");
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
            study.apply(settings,report,{},1.5F);
            report.complete.serial=report.recorded=5;
            report.complete.path=rhi::LocalReadPath::Subpass;
            study.apply(settings,report,{},1.5F);
            expect(study.describe().at("strength")==1.5 && study.describe().at("baseStrength")==.5 &&
                   study.sampleFrames()==1,"A draft light setting keeps a distinct base value");
            expect(bool(session.edit("npr.preview",{{"clean",false}})) && study.sampleFrames()==1,
                   "Reapplying the current visibility preserves timing samples");
            study.apply(settings,report,{},2.F);
            expect(!study.sampleFrames() && study.describe().at("strength")==2,
                   "A new draft light intensity starts a new sample window");
            study.apply(settings,report);
            expect(study.describe().at("strength")==.5 && !study.describe().at("strengthOverridden").get<bool>(),
                   "Releasing a draft restores study lighting");
            expect(bool(session.edit("document.open",{{"path",detail["file"]}})),"Open detail scene");
            session.pollTasks();
            expect(study.index()==1 && study.frozen() && study.path()==0 && study.layer()==0 &&
                   study.strength()==1.F,"New shot restores declared defaults");
            expect(study.cleanView() && study.switchMs()==0 && !study.cpu().frames && !study.gpu().frames && !study.frameGpu().frames,"New scene clears measurements");
            expect(!session.context().dirty(),"Preview does not dirty scene");
            expect(bool(session.edit("document.save")),"Save");
            EditorSession reopened(EditorContext::openProject(file),catalog);
            const auto& initial=dynamic_cast<const NprStudy&>(reopened.projectView());
            expect(initial.index()==0 && !initial.frozen(),"Reopen startup scene");
            expect(reopened.workspace().projectDetail("npr-study") &&
                   reopened.edits().registry().find("npr.describe"),"Project contributions installed");
            const auto plain=projects.create("scene",root/"plain","Plain");
            std::ofstream(root/"plain"/"npr-study.json") << "invalid inactive sidecar";
            reopened.setRecentProjectsPath(root/"recent.json");
            reopened.requestProject(plain);
            reopened.pollTasks();
            expect(!reopened.projectView().enabled() && !reopened.workspace().hasProjectDetails() &&
                   !reopened.workspace().offered("npr-study") && !reopened.edits().registry().find("npr.preview") &&
                   !reopened.edits().registry().find("npr.describe"),"Switch removes all study contributions");
            reopened.requestProject(EditorContext::openProject(file));
            reopened.pollTasks();
            expect(reopened.projectView().active() && reopened.documents().size()==2 &&
                   reopened.workspace().projectDetail("npr-study"),"Remount restores view and tabs");
        }
        const Json pose={{"name","Neutral"},{"label","Neutral Pose"}};
        write(Json::array({scene}),1,{{"posePreset",pose},{"editorChrome","standard"}});
        {
            const auto study=NprStudy::load(*first);
            expect(study.posePreset()=="Neutral" && !study.showPoseToggle() && !study.compactToolbar(),
                   "Legacy pose metadata does not opt in to a toggle");
        }
        {
            EditorSession author(first,catalog);
            const auto model=loadGltfAsset(first->scene().resources.at(0).path.u8string());
            const Json preset={{"id","Neutral"},{"schemaVersion",1},
                               {"skeletonFingerprint",expressionSkeletonFingerprint(model)}};
            expect(bool(author.edit("component.add",{{"type","azure.animator"}})) &&
                   bool(author.edit("animation.expression.apply",{{"preset",preset},{"weight",.75}})) &&
                   bool(author.edit("document.save")),"Author an animator expression on the first shot");
        }
        scene["subject"]=detail["subject"]="root";
        detail["initialTime"]=.7;
        auto optionalPose=pose;
        optionalPose["showToggle"]=true;
        write(Json::array({scene,detail}),1,{{"posePreset",optionalPose},
              {"preservePathAcrossScenes",true},{"editorChrome","study"}});
        {
            EditorSession session(EditorContext::openProject(file),catalog);
            auto& study=dynamic_cast<NprStudy&>(session.projectView());
            expect(study.showPoseToggle() && study.preservePathAcrossScenes() && study.compactToolbar() &&
                   study.editorChrome()=="study","Opt in to study controls");
            const auto graph=[&] { return session.edit("graph.describe").value.at("state"); };
            expect(study.cleanView() && graph().at("clean")==true,"Graph reflects the study toolbar");
            expect(!session.edit("graph.view",{{"clean",false},{"frozen",true}}) && study.cleanView(),
                   "Rejected graph freeze leaves the toolbar untouched");
            expect(bool(session.edit("graph.view",{{"clean",false},{"hud",true}})) && !study.cleanView() &&
                   graph().at("clean")==false && graph().at("hud")==true,"Graph edits the shared toolbar");
            expect(bool(session.edit("history.undo")) && study.cleanView() && graph().at("clean")==true,
                   "Graph undo restores study toolbar visibility");
            expect(bool(session.edit("graph.view",{{"hud",false}})) &&
                   bool(session.edit("graph.view",{{"hud",true}})) && study.cleanView() &&
                   graph().at("hud")==true,"The HUD can be shown without viewport tools");
            expect(bool(session.edit("npr.preview",{{"clean",false}})) && bool(session.edit("history.undo")) &&
                   !study.cleanView() && graph().at("clean")==false && graph().at("hud")==false,
                   "Undoing a HUD-only edit leaves the later study toolbar choice intact");
            const auto frames=session.animationFrames();
            expect(frames.size()==1 && frames.front().expression && frames.front().expression->id=="Neutral" &&
                   frames.front().expressionWeight==.75F && frames.front().time==.25,
                   "The first idle sample inherits the saved pose and its weight");
            std::vector<NodeAnimationFrame> timeline(1);
            timeline.front().node="root";
            timeline.front().time=1.5;
            study.pose(timeline);
            expect(timeline.size()==1 && !timeline.front().expression && timeline.front().time==1.5,
                   "An explicit animation timeline takes precedence over the study sample");
            expect(bool(session.edit("npr.preview",{{"path",1},{"strength",2},{"outline",false},
                          {"clean",false},{"layer",3},{"time",1.25},{"frozen",true}})),"Set preview options");
            const auto retained=[&] {
                return study.path()==1 && study.strength()==2.F && !study.outline() &&
                       !study.cleanView() && study.layer()==3;
            };
            expect(bool(session.edit("npr.preview",{{"home",true}})) && retained() &&
                   !study.frozen() && study.time()==.25,"Reset only the camera and animation");
            auto settings=session.viewScene().renderSettings;
            settings.pipeline=RenderPipelineSelection{"character.npr",{}};
            study.apply(settings,{},RenderSettings::RenderPath::Traditional);
            expect(study.describe().at("pathOverridden")==true,"First shot has a draft override");
            expect(bool(session.edit("document.open",{{"path",detail.at("file")}})),"Switch to detail");
            session.pollTasks();
            expect(study.index()==1 && retained() && study.frozen() && study.time()==.7 &&
                   study.describe().at("pathOverridden")==false,"Keep base controls, drop the old draft");
            expect(!session.animationFrames().at(0).expression,"The second shot has no authored pose");
            expect(bool(session.edit("document.open",{{"path",scene.at("file")}})),"Switch to portrait");
            session.pollTasks();
            expect(study.index()==0 && retained() && !study.frozen() && study.time()==.25 &&
                   session.animationFrames().at(0).expression && !session.context().dirty(),
                   "Round trip restores the per-shot pose without writing the level");
        }
        auto rejects=[&](const Json& scenes,int version=1,const Json& options={}) {
            write(scenes,version,options);
            bool failed=false;
            try {EditorSession candidate(EditorContext::openProject(file),catalog);}
            catch(const std::exception&) {failed=true;}
            expect(failed,"Invalid study must be rejected");
        };
        rejects(Json::array({scene}),2);
        rejects(Json::array({scene,scene}));
        rejects(Json::array());
        rejects(Json::array({scene}),1,{{"editorChrome","minimal"}});
        rejects(Json::array({scene}),1,{{"editorChrome",true}});
        rejects(Json::array({scene}),1,{{"preservePathAcrossScenes","true"}});
        optionalPose["showToggle"]=1;
        rejects(Json::array({scene}),1,{{"posePreset",optionalPose}});
        scene["file"]="assets:/../other.azurelevel";
        rejects(Json::array({scene}));
        std::filesystem::remove_all(root);
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<" in "<<root<<"\n";
        return 1;
    }
}
