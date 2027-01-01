#include "StoryWritingTools.hpp"
#include "StoryControls.hpp"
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
    return story::label(en,zh);
}

const char* issueName(const std::string& code) {
    struct Caption { const char *english, *traditional; };
    static const std::map<std::string,Caption> names={
        {"command",{"Invalid command or branch","指令或分支無效"}},
        {"automatic-flow",{"Automatic flow cannot advance","自動流程無法推進"}},
        {"gameplay",{"Incorrect gameplay binding","玩法綁定無效"}},
        {"unreachable",{"Unreachable node","無法到達"}},
        {"dead-end",{"Missing exit","缺少出口"}},
        {"blocked-choice",{"Choice never available","條件恆假"}},
        {"uninitialized",{"No initial value","變數沒有初值"}},
        {"unused",{"Unused variable","未使用變數"}},
        {"write-only",{"Variable never read","只寫變數"}},
        {"missing-audio",{"Missing Audio Source","音源不可用"}},
        {"missing-asset",{"Missing asset","缺少資產"}},
        {"conditional-exit",{"All exits require conditions","出口均有條件"}},
        {"hidden-fallback",{"Default route hidden","預設路線被遮蔽"}},
        {"missing-target",{"Missing destination","找不到目標"}},
        {"source",{"Invalid source file","源檔案校驗失敗"}},
        {"missing-action",{"Unknown button action","按鈕動作未登記"}},
        {"duplicate-element",{"Duplicate UI element","介面元素重名"}},
        {"missing-element",{"Missing UI element","缺少介面元素"}},
        {"skin-parse",{"Incomplete style check","皮膚檢查不完整"}},
        {"caption",{"Invalid rich text","富文字錯誤"}},
        {"invalid-table",{"Invalid table","資料表無效"}},
        {"missing-string",{"Missing translation","缺少譯文"}},
        {"translation-fields",{"Translation variables differ","譯文變數不一致"}},
        {"invalid-locale",{"Wrong language table","語言表不匹配"}},
        {"orphan-string",{"Unused translation","多餘譯文"}},
        {"duplicate-node",{"Duplicate node name","節點重名"}},
        {"invalid-string",{"Invalid translation","譯文無效"}},
        {"missing-table",{"Missing table","缺少資料表"}},
        {"analysis-limit",{"Check limit reached","達到分析上限"}}
    };
    const auto it=names.find(code);
    return it==names.end() ? story::label("Story issue","故事問題")
                           : story::label(it->second.english,it->second.traditional);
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
    if (ui::button(targets.c_str(),{ui::ButtonVariant::Default,false,routes.empty(),routes.empty() ?
                   story::label("This node has no connected destinations.","此節點尚未連接目的地。") :
                   story::label("Follow a connection without running the story.","沿連線查看下一個節點，不執行故事。")})) {
        view.routeFilter.Clear();
        ImGui::OpenPopup("##routes");
    }
    observe("story.check.routes");
    const bool searchable=routes.size()>12;
    if (searchable) ImGui::SetNextWindowSize({std::min(510*dpi,ImGui::GetIO().DisplaySize.x*.86F),
                                            std::min(398*dpi,ImGui::GetIO().DisplaySize.y*.65F)});
    else ImGui::SetNextWindowSizeConstraints({300*dpi,0},{530*dpi,365*dpi});
    if (!ImGui::BeginPopup("##routes")) return;
    if (searchable) {
        const bool changed=ui::searchField("##route-filter",trGraph("篩選去向…","Filter destinations..."),view.routeFilter);
        observe("story.check.route-filter");
        if (changed || ImGui::IsWindowAppearing()) ImGui::SetNextWindowScroll({0,0});
        ImGui::BeginChild("destinations",{0,0});
    }
    std::vector<std::size_t> rows;
    for (std::size_t j=0; j<routes.size(); ++j) {
        const auto& r=routes[j];
        if (!view.routeFilter.InputBuf[0] || r.label.find(view.routeFilter.InputBuf)!=std::string::npos ||
            text(nodes.at(r.target-1),"id").find(view.routeFilter.InputBuf)!=std::string::npos)
            rows.push_back(j);
    }
    if (rows.empty()) ImGui::TextDisabled("%s",trGraph("沒有匹配的去向","No matching routes"));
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

void reviewToolbar(const story::NodeEdit& ctx,story::GraphView& view,const nlohmann::json& doc) {
    using namespace story;
    const auto dpi=ctx.ui.dpi;
    auto& canvas=view.review;
    if (ui::beginToolbarStrip("review.tools")) {
        const float width=ImGui::GetContentRegionAvail().x;
        const float moreX=ImGui::GetCursorPosX()+width-1.2F*ImGui::GetFrameHeight();
        const auto* back=label("Back","返回");
        const auto* backHelp=label("Return to the previously visited node.","返回上一個檢視的節點。");
        const auto* focus=label("Focus Node","聚焦節點");
        const auto* focusHelp=label("Center this node in the review.","將此節點置於檢視畫面中央。");
        const auto* fit=label("Fit","顯示全部");
        const auto* fitHelp=label("Show the entire page.","顯示本頁所有節點。");
        const float navigation=ui::buttonWidth(back)+ui::buttonWidth(focus)+ui::buttonWidth(fit)+
                               3*ImGui::GetStyle().ItemSpacing.x;
        const bool compact=width<240*dpi+navigation;
        if (ui::searchField("##find",label("Search nodes...","搜尋節點…"),view.search,
                            std::clamp(width-150*dpi-(compact ? 0 : navigation),54*dpi,220*dpi))) view.searchReview(doc);
        ctx.ui.observe("story.check.search");
        hint(label("Search names, speakers, lines and choices in outline order.","依大綱順序搜尋名稱、說話者、對話與選項。"));
        if (!compact) {
            ImGui::SameLine();
            if (ui::button(focus,{ui::ButtonVariant::Toolbar,false,false,focusHelp})) canvas.focus=ui::GraphFocus::Selected;
            ctx.ui.observe("story.check.focus");
            ImGui::SameLine();
            if (ui::button(fit,{ui::ButtonVariant::Toolbar,false,false,fitHelp})) canvas.focus=ui::GraphFocus::FitAll;
            ctx.ui.observe("story.check.fit");
            ImGui::SameLine();
            if (ui::button(back,{ui::ButtonVariant::Toolbar,false,!view.canGoBack(),backHelp})) view.back();
            ctx.ui.observe("story.check.back");
        }
        ImGui::SameLine();
        const auto pageSize=view.page(doc,canvas.selectedNode).nodes.size();
        const auto first=view.first(),last=first+pageSize;
        drawRoutes(view,doc.at("nodes"),dpi,ctx.ui.observe);
        ImGui::SameLine();
        const auto index=view.hitIndex(),total=view.hits.size();
        if (view.search.InputBuf[0] && moreX-ImGui::GetCursorPosX()>98*dpi) {
            ImGui::TextDisabled(label("%zu / %zu matches","符合 %zu / %zu"),index<total ? index+1 : 0,total);
            ImGui::SameLine();
        }
        ImGui::SetCursorPosX(moreX);
        ui::toolbarOverflowMenu("review.more",[&] {
            if (compact) {
                if (menuItem(ctx,"story.check.focus",focus,focusHelp)) canvas.focus=ui::GraphFocus::Selected;
                if (menuItem(ctx,"story.check.fit",fit,fitHelp)) canvas.focus=ui::GraphFocus::FitAll;
                if (menuItem(ctx,"story.check.back",back,backHelp,view.canGoBack())) view.back();
            }
            ImGui::SeparatorText(label("Search","搜尋"));
            const auto* searchHelp=label("Enter a search that matches a node.","請輸入可找到節點的關鍵字。");
            if (menuItem(ctx,"story.check.match-prev",label("Previous Match","上一筆結果"),
                         total ? label("Select the previous result.","選取上一筆結果。") : searchHelp,total>0)) view.stepMatch(-1);
            if (menuItem(ctx,"story.check.match-next",label("Next Match","下一筆結果"),
                         total ? label("Select the next result.","選取下一筆結果。") : searchHelp,total>0)) view.stepMatch(1);
            if (view.order().size()>pageSize) {
                ImGui::SeparatorText(label("Pages","頁面"));
                ImGui::TextDisabled("%zu - %zu / %zu",first+1,last,view.order().size());
                if (menuItem(ctx,"story.check.page-prev",label("Previous Page","上一頁"),
                             label("Show the previous group of nodes.","顯示上一組節點。"),first>0)) view.visit(view.order()[first-1]);
                if (menuItem(ctx,"story.check.page-next",label("Next Page","下一頁"),
                             label("Show the next group of nodes.","顯示下一組節點。"),last<view.order().size())) view.visit(view.order()[last]);
            }
            ImGui::Separator();
            ImGui::TextDisabled("%s",label("Scroll to zoom. Right-drag to pan.","滾輪縮放，按住右鍵拖曳以平移。"));
        },label("More navigation options","更多導覽選項"));
        ctx.ui.observe("story.check.overflow");
    }
    ui::endToolbarStrip();
}
}

std::string story::drawChecks(const NodeEdit& ctx,GraphView& view,const nlohmann::json& snapshot,bool idle,bool open) {
    using Id=ui::NodeGraphId;
    const bool bound=!view.order().empty();
    const auto& doc=bound ? snapshot.at("document") : snapshot;
    const auto check=[&] {
        auto result=ctx.session.edit("story.check");
        if (!result) { ctx.error=ctx.session.lastError(); return false; }
        view.setReport(std::move(result.value));
        return true;
    };
    const auto* title=trGraph("驗證故事###StoryChecks","Validate Story###StoryChecks");
    if (open && idle && check()) {
        view.openReview(ctx.id);
        ImGui::OpenPopup(title);
    }
    if (!ImGui::IsPopupOpen(title) || view.report().is_null()) return {};
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(1360*ctx.ui.dpi,display.x*.94F),std::min(798*ctx.ui.dpi,display.y*.88F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({display.x*.5F,display.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return {};

    const auto theme=ui::ThemeTokens::dark();
    const auto count=[&](const char* key){return view.report().at(key).get<std::size_t>();};
    if (ui::button(label("Validate Again","重新驗證"),{ui::ButtonVariant::Default,false,!idle,
                   label("Refresh the list of story issues.","更新故事問題清單。")})) check();
    ctx.ui.observe("story.check.again");
    ImGui::SameLine();
    ImGui::TextColored(theme.accent,trGraph("可達  %zu / %zu","Reachable  %zu / %zu"),count("reachable"),count("nodes"));
    ImGui::SameLine();
    ImGui::TextColored(count("errors") ? theme.error : theme.muted,trGraph("錯誤  %zu","Errors  %zu"),count("errors"));
    ImGui::SameLine();
    ImGui::TextColored(count("warnings") ? theme.warning : theme.muted,trGraph("警告  %zu","Warnings  %zu"),count("warnings"));
    ImGui::SameLine();
    ImGui::TextDisabled(trGraph("提示  %zu","Notes  %zu"),count("notes"));
    const auto* close=trGraph("關閉","Close");
    const auto pos=ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x-ui::buttonWidth(close);
    if (pos>ImGui::GetCursorPosX()+8*ctx.ui.dpi) ImGui::SameLine(pos);
    if (ui::button(close,{ui::ButtonVariant::Toolbar,false,false,label("Return to the story.","返回故事。")}) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ctx.ui.observe("story.check.close");
    ImGui::Separator();

    const auto& rows=view.report().at("issues");
    const auto width=ImGui::GetContentRegionAvail().x;
    const auto rail=bound ? std::min(382*ctx.ui.dpi,width*.38F) : width;
    ImGui::BeginChild("report",{rail,0});
    ImGui::TextDisabled("%s",view.standalone() ? trGraph("目前故事","Current story") : trGraph("磁碟檔案","Files on disk"));
    const char* labels[]={trGraph("全部","All"),trGraph("錯誤","Errors"),trGraph("警告","Warnings"),trGraph("提示","Notes")};
    const char* kinds[]={"","error","warning","note"};
    for (int i=0; i<4; ++i) {
        if (i) ui::nextToolbarItem(ui::buttonWidth(labels[i]));
        if (ui::button(labels[i],{ui::ButtonVariant::Default,i==view.filter,false,
                       label("Filter issues by severity.","依嚴重程度篩選問題。")})) {view.filter=i; view.issue=-1;}
        ctx.ui.observe("story.check.filter."+std::to_string(i));
    }
    std::vector<int> visible;
    for (std::size_t i=0; i<rows.size(); ++i)
        if (!view.filter || rows[i].at("severity")==kinds[view.filter]) visible.push_back(static_cast<int>(i));

    const float listHeight=std::max(68*ctx.ui.dpi,ImGui::GetContentRegionAvail().y-168*ctx.ui.dpi);
    ImGui::BeginChild("issues",{0,listHeight},ImGuiChildFlags_Borders);
    if (visible.empty()) ImGui::TextDisabled("%s",trGraph("此分類沒有問題","No issues in this category"));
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
    if (count("omitted")) ImGui::TextDisabled(trGraph("另有 %zu 條問題","%zu more issues"),count("omitted"));
    if (view.issue>=0 && view.issue<static_cast<int>(rows.size())) {
        const auto& row=rows.at(view.issue);
        ImGui::SeparatorText(trGraph("檔案與字段","Location"));
        ImGui::TextWrapped("%s",text(row,"file").c_str());
        ImGui::TextColored(theme.accent,"%s",text(row,"field").c_str());
        ImGui::TextWrapped("%s",text(row,"message").c_str());
        if (!text(row,"node").empty() && view.find(text(row,"node"))==ui::noGraphId)
            ImGui::TextWrapped("%s",trGraph("目前預覽沒有這個節點。","This node is absent from the preview."));
    } else {
        ImGui::TextWrapped("%s",trGraph("選擇一項可查看檔案與字段。圖中顯示目前有效預覽。","Select an issue for its source. The graph shows the active preview."));
    }
    ImGui::EndChild();

    std::string requested;
    if (bound) {
        ImGui::SameLine();
        ImGui::BeginChild("review-graph",{0,0});
        const auto& nodes=doc.at("nodes");
        auto& canvas=view.review;
        reviewToolbar(ctx,view,doc);
        const auto height=std::max(72*ctx.ui.dpi,ImGui::GetContentRegionAvail().y-118*ctx.ui.dpi);
        const auto prior=canvas.selectedNode;
        const auto& graph=view.page(doc,canvas.selectedNode);
        story::frameTallNode(graph,canvas,height/ctx.ui.dpi);
        canvas=story::drawSharedWidget([&] {
            return ui::NodeGraphCanvas::draw("story.graph.review",graph,canvas,{0,height});
        });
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
            if (ui::button(label("Go to Node","前往節點"),{ui::ButtonVariant::Primary,false,!idle,
                           label("Close validation and edit this node.","關閉驗證視窗並編輯此節點。")})) {
                requested=text(node,"id");
                ImGui::CloseCurrentPopup();
            }
            ctx.ui.observe("story.check.locate");
            ImGui::SameLine();
            // Scrolling a long passage must never move the graph toolbar.
            ImGui::PushID(static_cast<int>(canvas.selectedNode));
            ImGui::BeginChild("excerpt",{0,0});
            ImGui::PushTextWrapPos(0);
            const auto line=story::graphSpeaker(doc,node)+"   "+node.value("text","");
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
