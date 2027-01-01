#include "StoryCanvasTools.hpp"
#include "StoryLabels.hpp"
#include "runtime/GameUi.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "plugins/narrative/authoring/StoryLayoutPreview.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace azurerender {
namespace {
using L=story::StoryLayout;
using Preview=story::LayoutPreview;
using Point=Preview::Point;
using Rect=Preview::Rect;

struct Space {
    Point origin, size;
    Rect project(const Rect& box) const {
        return {origin[0]+box[0]*size[0],origin[1]+box[1]*size[1],box[2]*size[0],box[3]*size[1]};
    }
    Point pointer(ImVec2 p) const {return {(p.x-origin[0])/size[0],(p.y-origin[1])/size[1]};}
};

constexpr unsigned handles[]={5,6,9,10,1,2,4,8}; // left, right, top and bottom bit set
constexpr ImGuiMouseCursor cursors[]={ImGuiMouseCursor_ResizeNWSE,ImGuiMouseCursor_ResizeNESW,
    ImGuiMouseCursor_ResizeNESW,ImGuiMouseCursor_ResizeNWSE,ImGuiMouseCursor_ResizeEW,
    ImGuiMouseCursor_ResizeEW,ImGuiMouseCursor_ResizeNS,ImGuiMouseCursor_ResizeNS};

Rect adjusted(const Preview& state,const Space& space,Point now,float threshold,Point& guides) {
    const auto& g=*state.gesture;
    auto next=g.original;
    if (std::hypot((now[0]-g.start[0])*space.size[0],(now[1]-g.start[1])*space.size[1])<1.5F)
        return next;
    for (unsigned i=0; i<2; ++i) {
        const auto mode=(g.handle>>(i*2))&3;
        if (g.handle && !mode) continue;
        const float size=g.original[i+2];
        const float floor=std::min(size,std::max(.001F,(i==0 ? 28.F : 18.F)/space.size[i]));
        const float delta=now[i]-g.start[i];
        float lo=g.original[i], hi=lo+size;
        if (mode==1) lo=std::clamp(lo+delta,0.F,std::max(0.F,hi-floor));
        else if (mode==2) hi=std::clamp(hi+delta,std::min(lo+floor,1.F),1.F);
        else { lo=std::clamp(lo+delta,0.F,std::max(0.F,1-size)); hi=lo+size; }
        float shift=0, nearest=threshold/space.size[i];
        const auto snap=[&](float point) {
            const auto compare=[&](float edge) {
                const auto amount=point-edge;
                if (std::abs(amount)>=nearest) return;
                const auto a=lo+(mode==2 ? 0.F : amount), b=hi+(mode==1 ? 0.F : amount);
                if (a<0 || b>1.000001F || b-a<floor-.000001F) return;
                nearest=std::abs(amount);shift=amount;
                guides[i]=space.origin[i]+point*space.size[i];
            };
            if (mode!=2) compare(lo);
            if (mode!=1) compare(hi);
            if (!mode) compare((lo+hi)*.5F);
        };
        if (threshold>0) {
            for (const auto n : {0.F,.5F,1.F}) snap(n);
            if (g.role!=L::Actors) for (auto role : {L::Dialog,L::Choices,L::Save,L::Load}) {
                if (role==g.role || (role==L::Choices && !state.choices())) continue;
                const auto& other=state.box(role);
                snap(other[i]);
                snap(other[i]+other[i+2]);
            }
        }
        if (mode!=2) lo+=shift;
        if (mode!=1) hi+=shift;
        next[i]=std::max(0.F,lo);
        next[i+2]=mode ? hi-lo : size;
    }
    return next;
}
} // namespace

void story::LayoutTool::overlay(const NodeEdit& ctx,const nlohmann::json& document,const EditorViewportCanvas& canvas) {
    const bool hovered=canvas.hovered;
    if (!preview_ || !canvas.gameUi || !canvas.gameUi->isPreview() || !canvas.width || !canvas.height) return;
    auto& s=*preview_;
    const auto& sequence=narrative::sequence(ctx.session);
    if (!s.error().empty() || !sequence.frame() || !sequence.scene() || s.node()!=sequence.cursor().id) return;
    const Point extent{static_cast<float>(canvas.width),static_cast<float>(canvas.height)};
    try {s.measure(*canvas.gameUi,extent);}
    catch (const std::exception& failure) {s.failed(failure.what());return;}
    if (!s.guides) return;
    const auto& scene=*sequence.scene();
    const Space screen{{canvas.image[0],canvas.image[1]},{canvas.image[2],canvas.image[3]}};
    const auto stageProjection=Layered2DProjection::make(scene,*sequence.frame(),extent);
    Space stage=screen;
    for (unsigned i=0;i<2;++i) {
        stage.origin[i]+=stageProjection.offset[i]*screen.size[i]/extent[i];
        stage.size[i]*=stageProjection.scale*scene.size[i]/extent[i];
    }
    const auto space=[&](L::Role role)->const Space& {return role==L::Actors ? stage : screen;};
    const auto pos=ImGui::GetMousePos();
    Point guides{-1,-1};
    if (s.gesture && s.gesture->handle>=0) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape) || !ImGui::IsWindowFocused()) {s.cancel();return;}
        const auto& active=space(s.gesture->role);
        const auto tolerance=s.snap && !ImGui::GetIO().KeyAlt ? 5*ctx.ui.dpi : 0.F;
        s.adjust(adjusted(s,active,active.pointer(pos),tolerance,guides));
    }

    const ImVec2 a{screen.origin[0],screen.origin[1]},b{a.x+screen.size[0],a.y+screen.size[1]};
    const auto theme=ui::ThemeTokens::dark();
    const auto font=ImGui::GetFontSize(), radius=5*ctx.ui.dpi;
    const auto dark=IM_COL32(13,21,38,240);
    const char* labels[]={story::label("Dialogue","對話框"),story::label("Cast","立繪區"),
                          story::label("Choices","選項框"),story::label("Save","存檔按鈕"),story::label("Load","讀檔按鈕")};
    const bool hasCast=!document.at("cast").empty();
    auto* draw=ImGui::GetWindowDrawList();
    draw->PushClipRect(a,b,true);
    L::Role hit=L::Count;
    int handle=0;
    const auto drawBox=[&](L::Role role) {
        if ((role==L::Choices && !s.choices()) || (role==L::Actors && !hasCast)) return;
        const auto r=space(role).project(s.box(role));
        const ImVec2 lo{r[0],r[1]},hi{lo.x+r[2],lo.y+r[3]};
        const bool selected=role==s.selected;
        auto tint=selected ? theme.warning : theme.accent;
        if (!selected) tint.w*=.82F;
        const auto color=ImGui::GetColorU32(tint);
        const auto id=std::string("story.layout.box.")+L::roles[role].name;
        ctx.ui.observeRect(id,r);
        draw->AddRect(lo,hi,dark,0,0,selected ? 4*ctx.ui.dpi : 2*ctx.ui.dpi);
        draw->AddRect(lo,hi,color,0,0,selected ? 2*ctx.ui.dpi : ctx.ui.dpi);
        const auto* title=labels[role];
        const auto w=ImGui::CalcTextSize(title).x+12*ctx.ui.dpi;
        const auto h=font+7*ctx.ui.dpi;
        const float x=std::max(a.x,std::min(lo.x+8*ctx.ui.dpi,b.x-w));
        const float y=lo.y>a.y+h ? lo.y-h : a.y;
        const ImVec2 tag{x,y},end{x+w,y+h};
        draw->AddRectFilled(tag,end,dark,2*ctx.ui.dpi);
        draw->AddText({tag.x+6*ctx.ui.dpi,tag.y+3*ctx.ui.dpi},color,title);
        if (hovered && (ImGui::IsMouseHoveringRect(lo,hi) || ImGui::IsMouseHoveringRect(tag,end))) hit=role;
    };
    for (auto role : {L::Actors,L::Dialog,L::Choices,L::Save,L::Load}) drawBox(role);
    if ((s.selected!=L::Choices || s.choices()) && (s.selected!=L::Actors || hasCast)) {
        const auto rect=space(s.selected).project(s.box(s.selected));
        for (unsigned k=0;k<8;++k) {
            const auto mask=handles[k];
            const auto edge=[&](unsigned i) {
                const auto flag=(mask>>(i*2))&3;
                const auto value=rect[i]+(flag==1 ? 0.F : flag==2 ? 1.F : .5F)*rect[i+2];
                const auto margin=std::min(radius,screen.size[i]*.5F);
                return std::clamp(value,screen.origin[i]+margin,screen.origin[i]+screen.size[i]-margin);
            };
            const float x=edge(0),y=edge(1);
            draw->AddRectFilled({x-radius,y-radius},{x+radius,y+radius},dark,ctx.ui.dpi);
            draw->AddRectFilled({x-radius+ctx.ui.dpi,y-radius+ctx.ui.dpi},{x+radius-ctx.ui.dpi,y+radius-ctx.ui.dpi},
                                ImGui::GetColorU32(theme.warning),ctx.ui.dpi);
            ctx.ui.observeRect("story.layout.handle."+std::to_string(k),{x-radius,y-radius,2*radius,2*radius});
            if (hovered && std::abs(pos.x-x)<=radius*1.7F && std::abs(pos.y-y)<=radius*1.7F) {
                hit=s.selected;
                handle=static_cast<int>(mask);
                ImGui::SetMouseCursor(cursors[k]);
            }
        }
    }
    if (guides[0]>=0) draw->AddLine({guides[0],a.y},{guides[0],b.y},IM_COL32(247,153,192,245),ctx.ui.dpi);
    if (guides[1]>=0) draw->AddLine({a.x,guides[1]},{b.x,guides[1]},IM_COL32(247,153,192,245),ctx.ui.dpi);
    draw->PopClipRect();
    if (hit!=L::Count && !handle) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    if (!s.gesture && hit!=L::Count && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        s.selected=hit;
        s.begin(handle,space(hit).pointer(pos));
    }
    if (s.gesture && s.gesture->handle>=0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) commit(ctx,document);
}
} // namespace azurerender
#endif
