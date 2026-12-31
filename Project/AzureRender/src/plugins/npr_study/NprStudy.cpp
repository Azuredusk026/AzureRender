#include "NprStudy.hpp"
#include "editor/plugins/ProjectToolbar.hpp"

#include "editor/plugins/EditorPluginContext.hpp"
#include "animation/ExpressionPose.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditRegistry.hpp"
#include "render/RenderContext.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>

namespace azurerender {
namespace {
void append(std::vector<double>& history,double value) {
    if(history.size()==180) history.erase(history.begin());
    history.push_back(value);
}
NprStudy::Metrics summarize(std::vector<double> values) {
    if(values.empty()) return {};
    std::sort(values.begin(),values.end());
    const auto n=static_cast<unsigned>(values.size());
    return {n,(values[(n-1)/2]+values[n/2])*.5,values[(n*95+99)/100-1],values.back()};
}
nlohmann::json metrics(const NprStudy::Metrics& m) {
    return {{"frames",m.frames},{"medianMs",m.median},{"p95Ms",m.p95},{"maxMs",m.maximum}};
}
}  // namespace

NprStudy NprStudy::load(const EditorContext& context) {
    NprStudy result;
    if(!context.isProject()) return result;
    const auto file=context.project().file.parent_path()/"npr-study.json";
    if(!std::filesystem::exists(file)) return result;
    if(std::filesystem::file_size(file)>64*1024) throw EditRejection("Study manifest exceeds 64 KiB");
    std::ifstream stream(file);
    const auto data=nlohmann::json::parse(stream);
    const auto& scenes=data.at("scenes");
    if(data.at("schemaVersion")!=1 || !scenes.is_array() || scenes.empty() || scenes.size()>16)
        throw EditRejection("Expected 1 to 16 scenes in a version 1 NPR study");
    result.preload_=data.value("preload",false);
    result.preservePathAcrossScenes_=data.value("preservePathAcrossScenes",false);
    const auto chrome=data.value("editorChrome",std::string("standard"));
    if(chrome!="standard" && chrome!="study")
        throw EditRejection("Study editorChrome must be standard or study");
    result.studyChrome_=chrome=="study";
    if (data.contains("posePreset")) {
        const auto& preset = data.at("posePreset");
        result.posePreset_ = preset.at("name").get<std::string>();
        result.poseLabel_ = preset.at("label").get<std::string>();
        result.showPoseToggle_ = preset.value("showToggle",false);
        if (result.posePreset_.empty() || result.posePreset_.size() > 40 ||
            result.posePreset_.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos ||
            result.poseLabel_.empty() || result.poseLabel_.size() > 64 ||
            result.poseLabel_.find("##") != std::string::npos || result.poseLabel_.find_first_of("\r\n\0", 0, 3) != std::string::npos)
            throw EditRejection("Invalid study pose preset name or label");
    }
    if(data.contains("resolution")) {
        const auto& size=data.at("resolution");
        if(!size.is_array() || size.size()!=2 || !size[0].is_number_unsigned() ||
            !size[1].is_number_unsigned() || size[0]<64 || size[1]<64 || size[0]>4096 || size[1]>4096)
            throw EditRejection("Study resolution must contain two dimensions in [64,4096]");
        result.renderWidth_=size[0].get<unsigned>();
        result.renderHeight_=size[1].get<unsigned>();
    }
    std::set<std::filesystem::path> paths;
    for(const auto& node:scenes) {
        Scene s{node.at("file").get<std::string>(),node.at("label").get<std::string>(),
            node.at("camera").get<std::string>(),node.at("subject").get<std::string>(),
            node.at("clip").get<unsigned>(),node.at("seconds").get<double>(),
            node.at("initialTime").get<double>(),node.at("animate").get<bool>()};
        if(s.file.find(":/")==std::string::npos || s.label.empty() || s.label.size()>100 ||
                s.label.find("##")!=std::string::npos || s.camera.empty() || s.subject.empty() ||
                !node.at("clip").is_number_unsigned() || node.at("clip")>65535 || !(s.seconds>0 && s.seconds<=3600)
                || !(s.initialTime>=0 && s.initialTime<s.seconds))
            throw EditRejection("Invalid camera, clip, range or label in NPR study");
        s.path=context.assets().resolveReference(s.file).lexically_normal();
        if(s.path.extension()!=".azurelevel" || !std::filesystem::is_regular_file(s.path) ||
                !paths.insert(s.path).second)
            throw EditRejection("Study scenes must be distinct mounted level files");
        result.scenes_.push_back(std::move(s));
    }
    result.selectDocument(context);
    return result;
}

bool NprStudy::selectDocument(const EditorContext& context) {
    const bool preserve=preservePathAcrossScenes_ && active();
    index_=~0u;
    expression_.reset();
    for(unsigned i=0;i<scenes_.size();++i) {
        if(context.scenePath().lexically_normal()!=scenes_[i].path) continue;
        index_=i;
        if(!preserve) {
            clean_=true;
            layer_=0;
            path_=0;
            strength_=1;
            outline_=context.scene().renderSettings.innerOutlineEnabled;
        }
        // Workbench overlays and measurement windows belong to the previous document.
        pathOverride_.reset();
        strengthOverride_.reset();
        frozen_=!current().animate;
        time_=current().initialTime;
        readExpression(context);
        cameraPending_=true;
        switchStart_={};
        switchMs_=0;
        width_=height_=0;
        resetSamples();
        return true;
    }
    return false;
}

void NprStudy::readExpression(const EditorContext& context) {
    // The study supplies its own clip and clock, but inherits the authored animator pose.
    expressionRevision_=context.revision();
    expression_.reset();
    expressionWeight_=1.F;
    const auto animator=context.componentData(current().subject,"azure.animator");
    if(animator.is_null()) return;
    const auto encoded=animator.value("expression",std::string());
    if(encoded.empty()) return;
    const auto preset=nlohmann::json::parse(encoded);
    if(preset.size()==1 && preset.contains("clipLayerTimes")) return;
    expression_=std::make_shared<const ExpressionPose>(expressionPoseFromJson(preset));
    expressionWeight_=animator.value("expressionWeight",1.F);
}

void NprStudy::synchronize(EditorSession& session,bool dynamic,unsigned initialPath) {
    dynamicSupported_=dynamic;
    if(!active() || session.playing()) return;
    if(expressionRevision_!=session.context().revision()) readExpression(session.context());
    if(!initialized_) {
        if(initialPath==2 && !dynamic)
            throw EditRejection("DRLR requested on a device without local read support");
        path_=initialPath;
        initialized_=true;
        for(const char* id:{"grid","camera","light","skeleton"})
            if(session.viewportOverlays().contains(id)) session.viewportOverlayPolicies()[id]="hidden";
    }
    if(cameraPending_) {
        cameraPending_=false;
        if(!session.edit("viewport.camera-preview",{{"node",current().camera}}))
            session.log("Study camera could not be restored");
    }
}

void NprStudy::advance(double delta) {
    if(active() && !frozen_ && delta>0 && std::isfinite(delta))
        time_=std::fmod(time_+delta,current().seconds);
}

void NprStudy::pose(std::vector<NodeAnimationFrame>& frames) const {
    if(!active()) return;
    const auto& scene=current();
    // A document's explicit timeline and expression take precedence over an idle pose.
    if(std::any_of(frames.begin(),frames.end(),[&](const auto& value){return value.node==scene.subject;})) return;
    NodeAnimationFrame frame;
    frame.node=scene.subject;
    frame.time=time_; frame.clip=scene.clip; frame.loop=true;
    frame.expression=expression_;
    frame.expressionWeight=expressionWeight_;
    frames.push_back(std::move(frame));
}

void NprStudy::resetSamples() {
    reset_=true;
    gpu_.clear(); frameGpu_.clear(); cpu_.clear(); intervals_.clear();
    previous_={};
}

void NprStudy::apply(RenderSettings& settings,const rhi::LocalReadReport& report,
                     std::optional<RenderSettings::RenderPath> previewPath,
                     std::optional<float> previewStrength) {
    if(!active() || !settings.pipeline || settings.pipeline->pipelineId!="character.npr") return;
    const auto now=Clock::now();
    const auto measuredPath = previewPath ? static_cast<unsigned>(*previewPath) : path_;
    if (measuredPath != pathOverride_.value_or(path_)) {
        switchStart_ = now;
        switchMs_ = 0;
        resetSamples();
    } else if (previewStrength.value_or(strength_) != strengthOverride_.value_or(strength_)) {
        resetSamples();
    }
    pathOverride_ = previewPath ? std::optional<unsigned>(measuredPath) : std::nullopt;
    strengthOverride_ = previewStrength;
    if(reset_) {
        boundary_=report.recorded;
        observed_=observedFrame_=boundary_;
        reset_=false;
    }
    if(previous_!=Clock::time_point{})
        append(intervals_,std::chrono::duration<double,std::milli>(now-previous_).count());
    previous_=now;
    const auto& sample=report.complete;
    if(sample.serial>observed_ && sample.serial>boundary_ && unsigned(sample.path)==measuredPath) {
        observed_=sample.serial;
        if(sample.width!=width_ || sample.height!=height_) {
            gpu_.clear(); frameGpu_.clear(); cpu_.clear(); intervals_.clear();
            width_=sample.width; height_=sample.height;
        }
        if(sample.hasTimestamp) append(gpu_,sample.gpuMs);
        append(cpu_,sample.cpuMs);
        if(switchStart_!=Clock::time_point{}) {
            switchMs_=std::chrono::duration<double,std::milli>(now-switchStart_).count();
            switchStart_={};
        }
    }
    const auto& frame=report.frame;
    if(frame.serial>observedFrame_ && frame.serial<=report.recorded && unsigned(frame.path)==measuredPath) {
        observedFrame_=frame.serial;
        append(frameGpu_,frame.gpuMs);
    }
    settings.renderPath=static_cast<RenderSettings::RenderPath>(path_);
    settings.innerOutlineEnabled=outline_;
    settings.localLightStrength=strength_;
    settings.localLightView=layer_==1?1:layer_==3?2:0;
    settings.diagnosticView=layer_==2?1:layer_==4?4:layer_==5?2:0;
}

void NprStudy::preview(const nlohmann::json& args) {
    if(!active()) throw EditRejection("Open a study scene first");
    if(args.empty()) throw EditRejection("Choose a study control");
    if((args.contains("path") && (args.at("path")<0 || args.at("path")>2)) ||
       (args.contains("layer") && (args.at("layer")<0 || args.at("layer")>5)))
        throw EditRejection("Unknown study control value");
    const auto path=args.value("path",int(path_));
    const auto layer=args.value("layer",int(layer_));
    const auto time=args.value("time",time_);
    const auto strength=args.value("strength",double(strength_));
    if(path<0 || path>2 || (path==2 && !dynamicSupported_)) throw EditRejection("Unavailable read path");
    if(layer<0 || layer>5) throw EditRejection("Unknown lighting layer");
    if(!(time>=0 && time<current().seconds)) throw EditRejection("Pose time outside the animation");
    if(!(strength>=0 && strength<=2)) throw EditRejection("Local lighting must be between zero and two");
    const bool outline=args.value("outline",outline_);
    const bool frozen=args.value("frozen",frozen_);
    const bool clean=args.value("clean",clean_);
    const bool home=args.value("home",false);
    if(!home && unsigned(path)==path_ && unsigned(layer)==layer_ && time==time_ &&
       static_cast<float>(strength)==strength_ && outline==outline_ && frozen==frozen_ && clean==clean_) return;
    if(path_!=unsigned(path) && !pathOverride_) {switchStart_=Clock::now();switchMs_=0;}
    path_=unsigned(path); layer_=unsigned(layer); time_=time;
    strength_=static_cast<float>(strength); outline_=outline; frozen_=frozen; clean_=clean;
    if(home) {cameraPending_=true;time_=current().initialTime;frozen_=!current().animate;}
    resetSamples();
}

NprStudy::Metrics NprStudy::gpu() const {return summarize(gpu_);}
NprStudy::Metrics NprStudy::frameGpu() const {return summarize(frameGpu_);}
NprStudy::Metrics NprStudy::cpu() const {return summarize(cpu_);}
NprStudy::Metrics NprStudy::intervals() const {return summarize(intervals_);}
unsigned NprStudy::sampleFrames() const noexcept {
    return static_cast<unsigned>(std::max({gpu_.size(),frameGpu_.size(),cpu_.size()}));
}

nlohmann::json NprStudy::describe() const {
    if(!active()) return {{"active",false}};
    return {{"active",true},{"scene",current().file},{"path",pathOverride_.value_or(path_)},{"layer",layer_},
        {"editorChrome",editorChrome()},{"showPoseToggle",showPoseToggle_},
        {"preservePathAcrossScenes",preservePathAcrossScenes_},
        {"basePath",path_},{"pathOverridden",pathOverride_.has_value()},
        {"strength",strengthOverride_.value_or(strength_)},{"baseStrength",strength_},
        {"strengthOverridden",strengthOverride_.has_value()},
        {"outline",outline_},{"frozen",frozen_},{"seconds",time_},{"clean",clean_},
        {"width",width_},{"height",height_},{"dynamicSupported",dynamicSupported_},
        {"gpuFrame",metrics(frameGpu())},{"gpu",metrics(gpu())},{"recording",metrics(cpu())},{"editor",metrics(intervals())},
        {"switchToRetirementMs",switchMs_}};
}

void registerNprStudyOperations(EditRegistry& registry,NprStudy& study) {
    using Json=nlohmann::json;
    const Json boolean={{"type","boolean"}},number={{"type","number"}},integer={{"type","integer"}};
    const Json strength={{"type","number"},{"minimum",0},{"maximum",2}};
    const Json fields={{"path",integer},{"layer",integer},{"outline",boolean},{"strength",strength},
        {"frozen",boolean},{"time",number},{"clean",boolean},{"home",boolean}};
    registry.add({"npr.preview",1,{{"type","object"},{"properties",fields}},false,false,true},
        [&study](EditorContext&,const Json& args)->Json {
            study.preview(args);
            return study.describe();
        });
    registry.add({"npr.describe",1,{{"type","object"},{"properties",Json::object()}},false,false,false},
        [&study](EditorContext&,const Json&)->Json {return study.describe();});
}

namespace {
class StudyPlugin final : public IEditorPlugin, public IProjectToolbar {
    NprStudy view_;
public:
    void draw(EditorSession& session, const EditorPanelUi& ui) override {
        drawStudyToolbar(session,ui);
    }
    void install(EditorPluginContext& c) override {
        c.services.provide<IProjectToolbar>(*this);
        if (!c.config.empty()) throw std::invalid_argument("Configure the study in npr-study.json");
        view_ = NprStudy::load(c.target);
        c.services.provide<ProjectView>(view_);
        c.services.provide(view_);
        registerNprStudyOperations(c.commands, view_);
        c.panels.registerFactory({"panel.npr-study",1,{"editor.panel"},{}},
            [this,&session=c.session] { return makeStudyPanel(session,view_); });
    }
    void shutdown() noexcept override {}
};
}
void registerNprStudy(EditorPluginRegistry& catalog) {
    catalog.registerFactory({"npr-study",1,{"editor.panel","editor.project-view"},{}},
        [] { return std::make_unique<StudyPlugin>(); });
}
}  // namespace azurerender
