#include "editor/ImGuiEditorLayer.hpp"
#include "editor/panels/StoryGraphView.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <string>
#include <vector>

namespace azurerender {
namespace {
const char* trGraph(const char* zh, const char* en) {
    return ui::language()==ui::Language::Chinese ? zh : en;
}

const char* issueName(const std::string& code) {
    if (ui::language()!=ui::Language::Chinese) return code.c_str();
    static const std::map<std::string,const char*> names={
        {"unreachable","无法到达"},{"dead-end","缺少出口"},{"blocked-choice","条件恒假"},
        {"uninitialized","变量没有初值"},{"unused","未使用变量"},{"write-only","只写变量"},
        {"missing-audio","音源不可用"},{"missing-asset","缺少资源"},{"conditional-exit","出口均有条件"},
        {"hidden-fallback","默认路线被遮蔽"},{"missing-target","找不到目标"},{"source","源文件校验失败"},
        {"missing-action","按钮动作未登记"},{"duplicate-element","界面元素重名"},
        {"missing-element","缺少界面元素"},{"skin-parse","皮肤检查不完整"},
        {"caption","富文本错误"},{"invalid-table","数据表无效"},{"missing-string","缺少译文"},
        {"translation-fields","译文变量不一致"},{"invalid-locale","语言表不匹配"},{"orphan-string","多余译文"},{"duplicate-node","节点重名"},
        {"invalid-string","译文无效"},{"missing-table","缺少数据表"},{"analysis-limit","达到分析上限"}};
    const auto it=names.find(code);
    return it==names.end() ? code.c_str() : it->second;
}

const std::string& text(const nlohmann::json& row,const char* key) {
    return row.at(key).get_ref<const std::string&>();
}
}

std::string ImGuiEditorLayer::drawStoryChecks(bool idle) {
    using Id=ui::NodeGraphId;
    auto& view=*storyGraph_;
    const bool bound=!view.order().empty();
    const auto& doc=bound ? storySnapshot_.at("document") : storySnapshot_;
    const auto check=[&] {
        auto result=session_->edit("story.check");
        if (!result) { storyError_=session_->lastError(); return false; }
        view.setReport(std::move(result.value));
        return true;
    };
    const auto* button=trGraph("检查剧本","Check story");
    const auto* title=trGraph("剧情图与剧本检查###StoryChecks","Story Graph and diagnostics###StoryChecks");
    ui::nextToolbarItem(ui::buttonWidth(button));
    if (ui::button(button,{ui::ButtonVariant::Default,false,!idle}) && check()) {
        view.review={};
        view.review.selectedNode=view.find(storyDraftNode_);
        view.search.clear();
        ImGui::OpenPopup(title);
    }
    observeWidget("story.check");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",trGraph("检查磁盘草稿，保留当前预览。","Scan the files on disk and keep the current preview."));
    if (!ImGui::IsPopupOpen(title) || view.report().is_null()) return {};
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(1360*dpi_,display.x*.94F),std::min(798*dpi_,display.y*.88F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({display.x*.5F,display.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return {};

    const auto theme=ui::ThemeTokens::dark();
    const auto choose=[&](Id id) {
        if (id==ui::noGraphId) return;
        view.review.selectedNode=id;
        view.review.selectedEdge=ui::noGraphId;
        view.review.focus=ui::GraphFocus::Selected;
    };
    const auto count=[&](const char* key){return view.report().at(key).get<std::size_t>();};
    if (ui::button(trGraph("重新检查","Run again"),{ui::ButtonVariant::Primary,false,!idle})) check();
    observeWidget("story.check.again");
    ImGui::SameLine();
    ImGui::TextColored(theme.accent,trGraph("可达  %zu / %zu","Reachable  %zu / %zu"),count("reachable"),count("nodes"));
    ImGui::SameLine();
    ImGui::TextColored(count("errors") ? theme.error : theme.muted,trGraph("错误  %zu","Errors  %zu"),count("errors"));
    ImGui::SameLine();
    ImGui::TextColored(count("warnings") ? theme.warning : theme.muted,trGraph("警告  %zu","Warnings  %zu"),count("warnings"));
    ImGui::SameLine();
    ImGui::TextDisabled(trGraph("提示  %zu","Notes  %zu"),count("notes"));
    const auto* close=trGraph("关闭","Close");
    const auto pos=ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x-ui::buttonWidth(close);
    if (pos>ImGui::GetCursorPosX()+8*dpi_) ImGui::SameLine(pos);
    if (ui::button(close) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    observeWidget("story.check.close");
    ImGui::Separator();

    const auto& rows=view.report().at("issues");
    const auto width=ImGui::GetContentRegionAvail().x;
    const auto rail=bound ? std::min(382*dpi_,width*.38F) : width;
    ImGui::BeginChild("report",{rail,0});
    ImGui::TextDisabled("%s",trGraph("磁盘草稿","Files on disk"));
    const char* labels[]={trGraph("全部","All"),trGraph("错误","Errors"),trGraph("警告","Warnings"),trGraph("提示","Notes")};
    const char* kinds[]={"","error","warning","note"};
    for (int i=0; i<4; ++i) {
        if (i) ui::nextToolbarItem(ui::buttonWidth(labels[i]));
        if (ui::button(labels[i],{ui::ButtonVariant::Default,i==view.filter})) {view.filter=i; view.issue=-1;}
        observeWidget("story.check.filter."+std::to_string(i));
    }
    std::vector<int> visible;
    for (std::size_t i=0; i<rows.size(); ++i)
        if (!view.filter || rows[i].at("severity")==kinds[view.filter]) visible.push_back(static_cast<int>(i));

    const float listHeight=std::max(68*dpi_,ImGui::GetContentRegionAvail().y-168*dpi_);
    ImGui::BeginChild("issues",{0,listHeight},ImGuiChildFlags_Borders);
    if (visible.empty()) ImGui::TextDisabled("%s",trGraph("此分类没有问题","No issues in this category"));
    const auto pitch=ImGui::GetTextLineHeightWithSpacing()*2+14*dpi_;
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(visible.size()),pitch);
    while (clipper.Step()) for (int i=clipper.DisplayStart; i<clipper.DisplayEnd; ++i) {
        const auto index=visible[i];
        const auto& row=rows.at(index);
        const auto& severity=text(row,"severity");
        const auto& node=text(row,"node");
        const auto color=severity=="error" ? theme.error : severity=="warning" ? theme.warning : theme.accent;
        const auto p=ImGui::GetCursorScreenPos();
        ImGui::PushID(index);
        if (ImGui::Selectable("##issue",view.issue==index,0,{0,pitch-ImGui::GetStyle().ItemSpacing.y})) {
            view.issue=index;
            choose(view.find(node));
        }
        observeWidget("story.issue."+std::to_string(index));
        ImGui::PopID();
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled({p.x,p.y+4*dpi_},{p.x+3*dpi_,p.y+pitch-8*dpi_},ImGui::GetColorU32(color),2*dpi_);
        const auto name=std::string(issueName(text(row,"code")))+(node.empty() ? "" : "    "+node);
        draw->AddText({p.x+11*dpi_,p.y+4*dpi_},ImGui::GetColorU32(color),name.c_str());
        const auto& field=text(row,"field");
        draw->AddText({p.x+11*dpi_,p.y+4*dpi_+ImGui::GetTextLineHeightWithSpacing()},
                      ImGui::GetColorU32(theme.text),(field.empty() ? text(row,"file") : field).c_str());
    }
    ImGui::EndChild();
    if (count("omitted")) ImGui::TextDisabled(trGraph("另有 %zu 条问题","%zu more issues"),count("omitted"));
    if (view.issue>=0 && view.issue<static_cast<int>(rows.size())) {
        const auto& row=rows.at(view.issue);
        ImGui::SeparatorText(trGraph("文件与字段","Location"));
        ImGui::TextWrapped("%s",text(row,"file").c_str());
        ImGui::TextColored(theme.accent,"%s",text(row,"field").c_str());
        ImGui::TextWrapped("%s",text(row,"message").c_str());
        if (!text(row,"node").empty() && view.find(text(row,"node"))==ui::noGraphId)
            ImGui::TextWrapped("%s",trGraph("当前预览没有这个节点。","This node is absent from the preview."));
    } else {
        ImGui::TextWrapped("%s",trGraph("选择一项可查看文件与字段。图中显示当前有效预览。","Select an issue for its source. The graph shows the active preview."));
    }
    ImGui::EndChild();

    std::string requested;
    if (bound) {
        ImGui::SameLine();
        ImGui::BeginChild("review-graph",{0,0});
        const auto& nodes=doc.at("nodes");
        auto& canvas=view.review;
        ImGui::SetNextItemWidth(std::min(190*dpi_,ImGui::GetContentRegionAvail().x*.36F));
        if (ui::inputText(trGraph("查找节点","Find node"),view.search)) {
            canvas.search=view.search;
            if (view.search.empty()) canvas.focus=ui::GraphFocus::FitAll;
            else for (const auto id : view.order()) {
                const auto& row=nodes[id-1];
                if (text(row,"id").find(view.search)!=std::string::npos ||
                    text(row,"text").find(view.search)!=std::string::npos) { choose(id); break; }
            }
        }
        observeWidget("story.check.search");
        ui::nextToolbarItem(ui::buttonWidth(trGraph("适应画布","Fit page")));
        if (ui::button(trGraph("适应画布","Fit page"))) canvas.focus=ui::GraphFocus::FitAll;
        observeWidget("story.check.fit");
        const auto& graph=view.page(doc,canvas.selectedNode);
        const auto first=view.first(), last=first+graph.nodes.size();
        if (view.order().size()>graph.nodes.size()) {
            ui::nextToolbarItem(170*dpi_);
            if (ui::button("<##back",{ui::ButtonVariant::Default,false,!first})) choose(view.order()[first-1]);
            ImGui::SameLine();
            ImGui::TextDisabled("%zu - %zu / %zu",first+1,last,view.order().size());
            ImGui::SameLine();
            if (ui::button(">##forward",{ui::ButtonVariant::Default,false,last==view.order().size()})) choose(view.order()[last]);
        }
        ImGui::TextDisabled("%s",trGraph("当前有效预览   /   滚轮缩放，拖动画布，双击聚焦",
                                        "Current preview   /   Scroll to zoom, drag to pan, double-click to focus"));
        const auto height=std::max(72*dpi_,ImGui::GetContentRegionAvail().y-118*dpi_);
        const auto prior=canvas.selectedNode;
        canvas=ui::NodeGraphCanvas::draw("story.graph.review",view.page(doc,canvas.selectedNode),canvas,{0,height});
        observeWidget("story.check.graph");
        if (canvas.selectedNode!=prior) view.issue=-1;
        if (canvas.selectedNode!=ui::noGraphId && canvas.selectedNode<=nodes.size()) {
            const auto& node=nodes.at(canvas.selectedNode-1);
            ImGui::TextColored(theme.accent,"%s    /    %s",view.section(canvas.selectedNode).c_str(),text(node,"id").c_str());
            if (ui::button(trGraph("定位到这句","Go to line"),{ui::ButtonVariant::Primary,false,!idle})) {
                requested=text(node,"id");
                ImGui::CloseCurrentPopup();
            }
            observeWidget("story.check.locate");
            ImGui::SameLine();
            ImGui::TextWrapped("%s   %s",story::graphSpeaker(doc,node).c_str(),text(node,"text").c_str());
        }
        ImGui::EndChild();
    }
    ImGui::EndPopup();
    return requested;
}
} // namespace azurerender
#endif
