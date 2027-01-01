#include "ViewportTools.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <algorithm>

namespace azurerender::material_graph {
namespace {
constexpr auto category = "camera-stack";
using Kind = CameraRenderType;
}

CameraPreview::~CameraPreview() {
    if (ImGui::GetCurrentContext()) release();
}

void CameraPreview::release() noexcept {
    for (const auto& [id,handle]:handles_) {
        // Host invalidation on scene changes may have retired this handle.
        try { operation_("preview.release",{{"handle",handle}}); } catch (...) {}
    }
    handles_.clear();
    operation_={};
    ready_=false;
    retry_=0;
}

void CameraPreview::refresh(const EditorContext& c) {
    if (document_==c.documentId() && revision_==c.revision()) return;
    release();
    if (document_!=c.documentId()) { mode_="off"; solo_.clear(); }
    document_=c.documentId();
    revision_=c.revision();
    layers_.clear();
    error_.clear();
    invalid_.clear();
    try { layers_ = resolveLayers(c); }
    catch (const std::exception& e) { invalid_=e.what(); }
    bool valid = false;
    for (const auto& l:layers_) if (mode_=="solo" ? l.request.cameraId==solo_ : l.request.renderType==Kind::Base)
        valid = true;
    if (!valid) mode_="off";
}

Json CameraPreview::status() const {
    return {{"mode",mode_},{"camera",solo_},{"opacity",opacity_},{"ready",ready_},
            {"views",handles_},{"error",invalid_.empty()?error_:invalid_}};
}

Json CameraPreview::describe(const EditorContext& c) {
    refresh(c);
    auto result = status();
    result["order"] = Json::array();
    for (const auto& l:layers_) result["order"].push_back(l.describe());
    return result;
}

void CameraPreview::configure(const EditorContext& c,const Json& args) {
    refresh(c);
    const auto mode = args.at("mode").get<std::string>();
    if (mode!="off" && mode!="stack" && mode!="solo") throw EditRejection("未知相机预览模式。");
    const auto id = mode=="solo" ? args.value("camera","") : std::string{};
    if (mode!="off") {
        if (!invalid_.empty()) throw EditRejection(invalid_);
        const bool found = std::any_of(layers_.begin(),layers_.end(),[&](const auto& l) {
            return mode=="stack" ? l.request.renderType==Kind::Base : l.request.cameraId==id;
        });
        if (!found) throw EditRejection("当前相机栈缺少对应的活动相机。");
        if (mode=="stack" && std::count_if(layers_.begin(),layers_.end(),
            [](const auto& l){return l.request.renderType!=Kind::TargetTexture;})>3)
            throw EditRejection("合成视图最多容纳三台相机，可切换单层查看。");
    }
    if (mode!=mode_ || solo_!=id) release();
    mode_=mode;
    solo_=id;
    opacity_=args.value("opacity",opacity_);
    error_.clear();
}

void CameraPreview::draw(EditorSession& s,PreviewTextures& textures,const EditorViewportCanvas& canvas) {
    const auto& api = s.developerServices();
    const auto& policies = s.viewportOverlayPolicies();
    if (mode_=="off" || s.playing() || s.building() || canvas.sampling ||
        (policies.count(category) && policies.at(category)=="hidden")) {
        if (!handles_.empty()) release();
        return;
    }
    refresh(s.context());
    if (mode_=="off" || ImGui::GetTime()<retry_) return;
    ready_=false;
    try {
        if (!api.operation || !api.image) throw EditRejection("相机预览服务不可用。");
        operation_ = api.operation;
        std::vector<ImTextureID> frames;
        for (const auto& l:layers_) {
            const auto& id = l.request.cameraId;
            if (mode_=="solo" ? id!=solo_ : l.request.renderType==Kind::TargetTexture) continue;
            if (!handles_.count(id)) {
                const auto handle = operation_("preview.create",l.view).at("handle").get<std::uint64_t>();
                handles_.emplace(id,handle);
            }
            const auto handle = handles_.at(id);
            operation_("preview.request",{{"handle",handle}});
            frames.push_back(textures.sample(api,handle));
        }
        error_.clear();
        if (frames.empty() || std::find(frames.begin(),frames.end(),ImTextureID{})!=frames.end()) return;
        const auto& rect = canvas.image;
        const float d=canvas.ui.dpi;
        const float w=std::min({480*d,rect[2]*.48F,rect[3]*.85F}), h=w*9/16;
        const ImVec2 a{rect[0]+14*d,rect[1]+42*d}, b{a.x+w,a.y+h};
        auto* draw=ImGui::GetWindowDrawList();
        draw->PushClipRect({rect[0],rect[1]},{rect[0]+rect[2],rect[1]+rect[3]},true);
        draw->AddRectFilled({a.x-2*d,a.y-28*d},{b.x+2*d,b.y+2*d},IM_COL32(21,23,31,248),3*d);
        const auto title = std::string(ui::tr(mode_=="stack" ? "Camera Stack" : "Camera"))+"  /  "+
                           (mode_=="stack" ? std::to_string(frames.size()) : solo_);
        draw->AddText({a.x+8*d,a.y-22*d},IM_COL32(232,234,251,255),title.c_str());
        for (std::size_t i=0;i<frames.size();++i)
            draw->AddImage(frames[i],a,b,{0,0},{1,1},IM_COL32(255,255,255,i?int(opacity_*255):255));
        draw->PopClipRect();
        canvas.ui.observeRect("mg.camera.image",{a.x,a.y,w,h});
        ready_=true;
    } catch (const std::exception& e) {
        error_=e.what();
        release();
        retry_=ImGui::GetTime()+.5;
    }
}

void CameraPreview::install(ViewportOverlayRegistry& overlays,EditRegistry& commands,EditorSession& s,
                            PreviewTextures& textures) {
    using editor_commands::schema;
    overlays.add(category,"Camera Stack",cameraFrames);
    overlays.addCanvas(category,[this,&s,&textures](const auto& canvas){ draw(s,textures,canvas); });
    commands.add({"mg.cameras",1,schema()},[this](EditorContext& c,const Json&){return describe(c);});
    const Json mode{{"type","string"},{"enum",{"off","solo","stack"}}};
    const Json opacity{{"type","number"},{"minimum",0},{"maximum",1}};
    commands.add({"mg.camera",1,schema({{"mode",mode},{"camera",{{"type","string"}}},{"opacity",opacity}},{"mode"}),
        false,false,true},[this](EditorContext& c,const Json& args) {
            configure(c,args);
            return describe(c);
        });
}

void CameraPreview::panel(EditorSession& session,const EditorPanelUi& ui) {
    refresh(session.context());
    const auto select = [&](const std::string& mode,const std::string& id={},float opacity=-1.F) {
        auto result=session.edit("mg.camera",{{"mode",mode},{"camera",id},{"opacity",opacity<0?opacity_:opacity}});
        if (!result) error_=result.diagnostics.front().value("message",ui::tr("Camera preview unavailable."));
    };
    if (ui::button(ui::tr("Preview Stack"),{ui::ButtonVariant::Toolbar,mode_=="stack"})) select("stack");
    ui.observe("mg.camera.stack");
    ImGui::SameLine();
    if (ui::button(ui::tr("Stop Preview"),{ui::ButtonVariant::Toolbar,mode_=="off"})) select("off");
    ui.observe("mg.camera.off");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140*ui.dpi);
    float alpha=opacity_;
    if (ImGui::SliderFloat(ui::tr("Opacity"),&alpha,0,1,"%.2f")) select(mode_,solo_,alpha);
    ui.observe("mg.camera.opacity");
    ImGui::TextDisabled("%s",ui::tr("Preview the stack in order, or select a single camera."));
    if (!invalid_.empty() || !error_.empty()) ui::resultMessage(invalid_.empty()?error_:invalid_,true);
    if (layers_.empty()) ImGui::TextDisabled("%s",ui::tr("No active cameras."));
    int index=0;
    for (const auto& l:layers_) {
        const auto& r = l.request;
        ImGui::PushID(r.cameraId.c_str());
        if (ui::button(ui::tr("Preview"),{ui::ButtonVariant::Toolbar,mode_=="solo" && r.cameraId==solo_}))
            select("solo",r.cameraId);
        ui.observe("mg.camera."+r.cameraId);
        ImGui::SameLine();
        if (ui::button(ui::tr("View in Scene"),{ui::ButtonVariant::Toolbar}))
            session.edit("viewport.camera-preview",{{"node",r.cameraId}});
        ui.observe("mg.camera.focus."+r.cameraId);
        ImGui::SameLine();
        const auto name = l.describe().at("type").get<std::string>();
        ImGui::Text("%02d   %-14s  %s   P%lld   %s   %s",++index,name.c_str(),r.cameraId.c_str(),
            static_cast<long long>(r.priority),r.baseCamera.c_str(),l.target.c_str());
        ImGui::PopID();
    }
}
}
