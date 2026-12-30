#include "StoryWritingTools.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "plugins/narrative/panels/StoryGraphView.hpp"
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
        {"command","指令或分支无效"},{"automatic-flow","自动流程无法推进"},{"gameplay","玩法绑定无效"},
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

// Route ports retain their original identity when the author narrows a
// long list. Following an outgoing edge never executes story actions.
template<class Observe>
void drawRoutes(story::GraphView& view,const nlohmann::json& nodes,float dpi,Observe observe) {
    const auto& routes=view.routes(view.review.selectedNode);
    const auto targets=std::string(trGraph("去向  ","Routes  "))+std::to_string(routes.size());
    ui::nextToolbarItem(ui::buttonWidth(targets.c_str()));
    if (ui::button(targets.c_str(),{ui::ButtonVariant::Default,false,routes.empty()})) {
        view.routeFilter.clear();
        ImGui::OpenPopup("##routes");
    }
    observe("story.check.routes");
    const bool searchable=routes.size()>12;
    if (searchable) ImGui::SetNextWindowSize({std::min(510*dpi,ImGui::GetIO().DisplaySize.x*.86F),
                                            std::min(398*dpi,ImGui::GetIO().DisplaySize.y*.65F)});
    else ImGui::SetNextWindowSizeConstraints({300*dpi,0},{530*dpi,365*dpi});
    if (!ImGui::BeginPopup("##routes")) return;
    if (searchable) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.70F);
        const bool changed=ui::inputText(trGraph("筛选去向","Filter routes"),view.routeFilter);
        observe("story.check.route-filter");
        if (changed || ImGui::IsWindowAppearing()) ImGui::SetNextWindowScroll({0,0});
        ImGui::BeginChild("destinations",{0,0});
    }
    std::vector<std::size_t> rows;
    for (std::size_t j=0; j<routes.size(); ++j) {
        const auto& r=routes[j];
        if (view.routeFilter.empty() || r.label.find(view.routeFilter)!=std::string::npos ||
            text(nodes.at(r.target-1),"id").find(view.routeFilter)!=std::string::npos)
            rows.push_back(j);
    }
    if (rows.empty()) ImGui::TextDisabled("%s",trGraph("没有匹配的去向","No matching routes"));
    auto destination=ui::noGraphId;
    ImGuiListClipper options;
    options.Begin(static_cast<int>(rows.size()),ImGui::GetTextLineHeightWithSpacing());
    while (options.Step()) for (int i=options.DisplayStart; i<options.DisplayEnd; ++i) {
        const auto j=rows[i];
        const auto& route=routes[j];
        const auto& id=text(nodes.at(route.target-1),"id");
        const auto name=std::to_string(j+1)+"   "+id+"    /    "+route.label.substr(0,route.label.find_first_of("\r\n"));
        ImGui::PushID(static_cast<int>(j));
        if (ImGui::Selectable(name.c_str(),false,ImGuiSelectableFlags_NoAutoClosePopups))
            destination=route.target;
        observe("story.check.route."+std::to_string(route.port));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && ImGui::BeginTooltip()) {
            ImGui::PushTextWrapPos(ImGui::GetFontSize()*36);
            ImGui::TextUnformatted(view.section(route.target).c_str());
            ImGui::TextUnformatted(route.label.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        ImGui::PopID();
    }
    if (searchable) ImGui::EndChild();
    // A Selectable inside a scrolling child cannot close its parent's
    // popup automatically. Close it here so the next click hits the graph.
    if (destination!=ui::noGraphId) {
        ImGui::CloseCurrentPopup();
        view.visit(destination);
    }
    ImGui::EndPopup();
}
}

std::string story::drawChecks(const NodeEdit& ctx,GraphView& view,const nlohmann::json& snapshot,bool idle) {
    using Id=ui::NodeGraphId;
    const bool bound=!view.order().empty();
    const auto& doc=bound ? snapshot.at("document") : snapshot;
    const auto check=[&] {
        auto result=ctx.session.edit("story.check");
        if (!result) { ctx.error=ctx.session.lastError(); return false; }
        view.setReport(std::move(result.value));
        return true;
    };
    const auto* button=trGraph("检查剧本","Check story");
    const auto* title=trGraph("剧情图与剧本检查###StoryChecks","Story Graph and diagnostics###StoryChecks");
    ui::nextToolbarItem(ui::buttonWidth(button));
    if (ui::button(button,{ui::ButtonVariant::Default,false,!idle}) && check()) {
        view.openReview(ctx.id);
        ImGui::OpenPopup(title);
    }
    ctx.ui.observe("story.check");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",trGraph("检查磁盘草稿，保留当前预览。","Scan the files on disk and keep the current preview."));
    if (!ImGui::IsPopupOpen(title) || view.report().is_null()) return {};
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(1360*ctx.ui.dpi,display.x*.94F),std::min(798*ctx.ui.dpi,display.y*.88F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({display.x*.5F,display.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return {};

    const auto theme=ui::ThemeTokens::dark();
    const auto count=[&](const char* key){return view.report().at(key).get<std::size_t>();};
    if (ui::button(trGraph("重新检查","Run again"),{ui::ButtonVariant::Primary,false,!idle})) check();
    ctx.ui.observe("story.check.again");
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
    if (pos>ImGui::GetCursorPosX()+8*ctx.ui.dpi) ImGui::SameLine(pos);
    if (ui::button(close) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ctx.ui.observe("story.check.close");
    ImGui::Separator();

    const auto& rows=view.report().at("issues");
    const auto width=ImGui::GetContentRegionAvail().x;
    const auto rail=bound ? std::min(382*ctx.ui.dpi,width*.38F) : width;
    ImGui::BeginChild("report",{rail,0});
    ImGui::TextDisabled("%s",trGraph("磁盘草稿","Files on disk"));
    const char* labels[]={trGraph("全部","All"),trGraph("错误","Errors"),trGraph("警告","Warnings"),trGraph("提示","Notes")};
    const char* kinds[]={"","error","warning","note"};
    for (int i=0; i<4; ++i) {
        if (i) ui::nextToolbarItem(ui::buttonWidth(labels[i]));
        if (ui::button(labels[i],{ui::ButtonVariant::Default,i==view.filter})) {view.filter=i; view.issue=-1;}
        ctx.ui.observe("story.check.filter."+std::to_string(i));
    }
    std::vector<int> visible;
    for (std::size_t i=0; i<rows.size(); ++i)
        if (!view.filter || rows[i].at("severity")==kinds[view.filter]) visible.push_back(static_cast<int>(i));

    const float listHeight=std::max(68*ctx.ui.dpi,ImGui::GetContentRegionAvail().y-168*ctx.ui.dpi);
    ImGui::BeginChild("issues",{0,listHeight},ImGuiChildFlags_Borders);
    if (visible.empty()) ImGui::TextDisabled("%s",trGraph("此分类没有问题","No issues in this category"));
    const auto pitch=ImGui::GetTextLineHeightWithSpacing()*2+14*ctx.ui.dpi;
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
            view.visit(view.find(node));
            view.issue=index;
        }
        ctx.ui.observe("story.issue."+std::to_string(index));
        ImGui::PopID();
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled({p.x,p.y+4*ctx.ui.dpi},{p.x+3*ctx.ui.dpi,p.y+pitch-8*ctx.ui.dpi},ImGui::GetColorU32(color),2*ctx.ui.dpi);
        const auto name=std::string(issueName(text(row,"code")))+(node.empty() ? "" : "    "+node);
        draw->AddText({p.x+11*ctx.ui.dpi,p.y+4*ctx.ui.dpi},ImGui::GetColorU32(color),name.c_str());
        const auto& field=text(row,"field");
        draw->AddText({p.x+11*ctx.ui.dpi,p.y+4*ctx.ui.dpi+ImGui::GetTextLineHeightWithSpacing()},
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
        ImGui::SetNextItemWidth(std::min(190*ctx.ui.dpi,ImGui::GetContentRegionAvail().x*.36F));
        if (ui::inputText(trGraph("查找节点","Find node"),view.search)) view.searchReview(doc);
        ctx.ui.observe("story.check.search");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",trGraph("按大纲查找标识、人物、对白和选项",
            "Search IDs, speakers, lines and choices in outline order"));
        if (!view.search.empty()) {
            ui::nextToolbarItem(155*ctx.ui.dpi);
            const auto index=view.hitIndex(), total=view.hits.size();
            if (ui::button("<##match",{ui::ButtonVariant::Default,false,!total})) view.stepMatch(-1);
            ctx.ui.observe("story.check.match-prev");
            ImGui::SameLine();
            ImGui::TextDisabled("%zu / %zu",index<total ? index+1 : 0,total);
            ImGui::SameLine();
            if (ui::button(">##match",{ui::ButtonVariant::Default,false,!total})) view.stepMatch(1);
            ctx.ui.observe("story.check.match-next");
        }
        const auto* focus=trGraph("聚焦当前句","Focus line");
        ui::nextToolbarItem(ui::buttonWidth(focus));
        if (ui::button(focus)) canvas.focus=ui::GraphFocus::Selected;
        ctx.ui.observe("story.check.focus");
        ui::nextToolbarItem(ui::buttonWidth(trGraph("适应画布","Fit page")));
        if (ui::button(trGraph("适应画布","Fit page"))) canvas.focus=ui::GraphFocus::FitAll;
        ctx.ui.observe("story.check.fit");
        const auto pageSize=view.page(doc,canvas.selectedNode).nodes.size();
        const auto first=view.first(), last=first+pageSize;
        if (view.order().size()>pageSize) {
            ui::nextToolbarItem(176*ctx.ui.dpi);
            if (ui::button("<##back",{ui::ButtonVariant::Default,false,!first})) view.visit(view.order()[first-1]);
            ctx.ui.observe("story.check.page-prev");
            ImGui::SameLine();
            ImGui::TextDisabled("%zu - %zu / %zu",first+1,last,view.order().size());
            ImGui::SameLine();
            if (ui::button(">##forward",{ui::ButtonVariant::Default,false,last==view.order().size()}))
                view.visit(view.order()[last]);
            ctx.ui.observe("story.check.page-next");
        }
        const auto* previous=trGraph("返回上一处","Back");
        if (ui::button(previous,{ui::ButtonVariant::Default,false,!view.canGoBack()})) view.back();
        ctx.ui.observe("story.check.back");
        view.page(doc,canvas.selectedNode);
        drawRoutes(view,nodes,ctx.ui.dpi,ctx.ui.observe);
        const auto* hint=trGraph("滚轮缩放，右键拖动，双击聚焦",
                                 "Scroll to zoom, right-drag to pan, double-click to focus");
        ui::nextToolbarItem(ImGui::CalcTextSize(hint).x);
        ImGui::TextDisabled("%s",hint);
        const auto height=std::max(72*ctx.ui.dpi,ImGui::GetContentRegionAvail().y-118*ctx.ui.dpi);
        const auto prior=canvas.selectedNode;
        const auto& graph=view.page(doc,canvas.selectedNode);
        story::frameTallNode(graph,canvas,height/ctx.ui.dpi);
        canvas=ui::NodeGraphCanvas::draw("story.graph.review",graph,canvas,{0,height});
        ctx.ui.observe("story.check.graph");
        // Clicking a wire or the background keeps the current outline page.
        if (canvas.selectedNode==ui::noGraphId) canvas.selectedNode=prior;
        else if (canvas.selectedNode!=prior) {
            const auto selected=canvas.selectedNode;
            const auto request=canvas.focus;
            canvas.selectedNode=prior;
            view.visit(selected);
            canvas.focus=request;
        }
        if (canvas.selectedNode!=ui::noGraphId && canvas.selectedNode<=nodes.size()) {
            const auto& node=nodes.at(canvas.selectedNode-1);
            ImGui::TextColored(theme.accent,"%s    /    %s",view.section(canvas.selectedNode).c_str(),text(node,"id").c_str());
            if (ui::button(trGraph("定位到这句","Go to line"),{ui::ButtonVariant::Primary,false,!idle})) {
                requested=text(node,"id");
                ImGui::CloseCurrentPopup();
            }
            ctx.ui.observe("story.check.locate");
            ImGui::SameLine();
            // Scrolling a long passage must never move the graph toolbar.
            ImGui::PushID(static_cast<int>(canvas.selectedNode));
            ImGui::BeginChild("excerpt",{0,0});
            ImGui::PushTextWrapPos(0);
            const auto line=story::graphSpeaker(doc,node)+"   "+text(node,"text");
            ImGui::TextUnformatted(line.c_str(),line.c_str()+line.size());
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
            ctx.ui.observe("story.check.excerpt");
            ImGui::PopID();
        }
        ImGui::EndChild();
    }
    ImGui::EndPopup();
    return requested;
}
} // namespace azurerender
#endif
