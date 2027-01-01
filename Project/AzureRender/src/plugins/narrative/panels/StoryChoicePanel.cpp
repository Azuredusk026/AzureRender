#include "StoryWritingTools.hpp"
#include "StoryLabels.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "plugins/narrative/panels/StoryExpressionControls.hpp"
#include "plugins/narrative/panels/StoryGraphView.hpp"
#include "plugins/narrative/panels/StoryListItem.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
namespace story {
// Only the selected row is mutable. Search results refer to original array
// indices, never positions in the filtered list or translated labels.
struct ChoiceDraft {
    using Json=nlohmann::json;
    std::string node, search, variableSearch, message;
    std::uint64_t generation=0;
    std::size_t index=0, count=0;
    int position=1;
    Json original, value;
    bool removing=false;
    std::vector<std::size_t> visible;

    bool adding() const { return original.is_null(); }
    bool selected() const { return adding() || !visible.empty(); }
    bool moving() const { return position!=static_cast<int>(index+1); }
    bool changed() const { return adding() || original!=value; }
    bool pending() const { return removing || moving() || changed(); }

    void select(const Json& choices,std::size_t row,bool copy=false) {
        message.clear();
        variableSearch.clear();
        removing=false;
        index=row;
        count=choices.size();
        position=static_cast<int>(index+1);
        if (row<count) original=value=choices.at(row);
        else {
            original=nullptr;
            if (!copy) value={{"text",""}};
            value.erase("id");
            value.erase("next");
            value.erase("input");
            value.erase("link");
        }
    }
    void filter(const Json& choices) {
        visible.clear();
        for (std::size_t i=0; i<choices.size(); ++i) {
            const auto& row=choices[i];
            const auto has=[&](const char* field) {
                return row.contains(field) &&
                       row.at(field).get_ref<const std::string&>().find(search)!=std::string::npos;
            };
            if (search.empty() || has("id") || has("text") || has("next") || has("link") ||
                std::to_string(i+1)==search) visible.push_back(i);
        }
    }
    Json request(const Json& choices) const {
        Json args={{"node",node},{"index",index}};
        if (!adding()) args["expected"]=original;
        if (removing) args["action"]="remove";
        else if (moving()) {
            args["action"]="move";
            args["to"]=position-1;
            args["destination"]=choices.at(position-1);
        } else {
            args["action"]=adding() ? "add" : "set";
            args["value"]=value;
        }
        return args;
    }
};
} // namespace story

namespace {
using Json=nlohmann::json;
using Draft=story::ChoiceDraft;
const char* tr(const char* zh,const char* en) {
    return story::label(en,zh);
}

std::string destination(const Json& row) {
    if (row.contains("link")) return std::string(tr("活動  ","Activity  "))+row.at("link").get<std::string>();
    return row.value("next",tr("待連線","Not connected"));
}

template<class Observe>
void drawList(Draft& state,const Json& rows,std::size_t limit,float dpi,Observe observe) {
    ImGui::TextDisabled(tr("原稿  %zu / %zu","Choices  %zu / %zu"),rows.size(),limit);
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.68F);
    ImGui::BeginDisabled(state.pending());
    const auto changed=ui::inputText(tr("查找選項","Find"),state.search);
    ImGui::EndDisabled();
    observe("search");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",tr("按序號、正文、識別碼或目標查找",
        "Match position, text, key or target"));
    if (changed) {
        state.filter(rows);
        if (!state.visible.empty()) state.select(rows,state.visible.front());
        ImGui::SetNextWindowScroll({0,0});
    }
    ImGui::BeginChild("rows",{0,std::max(64*dpi,ImGui::GetContentRegionAvail().y-42*dpi)},ImGuiChildFlags_Borders);
    ImGui::BeginDisabled(state.pending());
    if (state.visible.empty()) ImGui::TextDisabled("%s",rows.empty() ? tr("新建第一個選項","Create the first choice")
                                                                    : tr("沒有匹配項","No matching choices"));
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(state.visible.size()),story::itemPitch(dpi));
    while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
        const auto index=state.visible[i];
        const auto& row=rows[index];
        const auto position=std::to_string(index+1);
        const auto label=position+"    "+row.at("text").get<std::string>();
        auto info=destination(row);
        if (row.contains("when") && !row.at("when").empty()) info+=tr("    有條件","    Conditional");
        if (row.contains("set") && !row.at("set").empty()) info+=tr("    賦值","    Sets values");
        if (story::listItem(static_cast<int>(index),index==state.index,label,info,dpi))
            state.select(rows,index);
        observe("row."+position);
    }
    ImGui::EndDisabled();
    ImGui::EndChild();
    const bool locked=state.pending() || rows.size()>=limit;
    if (ui::button(tr("+ 添加選項","+ Add choice"),{ui::ButtonVariant::Default,false,locked}))
        state.select(rows,rows.size());
    observe("add");
    ImGui::SameLine();
    if (ui::button(tr("復制為新項","Duplicate"),{ui::ButtonVariant::Default,false,locked || state.visible.empty()}))
        state.select(rows,rows.size(),true);
    observe("duplicate");
    ImGui::SameLine();
    ImGui::TextDisabled("%zu / %zu",state.visible.size(),rows.size());
}

template<class Observe>
void drawFields(const EditorContext& context,Draft& state,const Json& doc,const story::GraphView& graph,float dpi,Observe observe) {
    const auto theme=ui::ThemeTokens::dark();
    const auto pos=std::to_string(state.index+1);
    ImGui::TextColored(theme.accent,tr("第 %s 項","Choice %s"),pos.c_str());
    if (!graph.standalone()) {
        ImGui::SameLine();
        if (state.adding()) ImGui::TextDisabled("%s",tr("自動產生翻譯鍵","Automatic translation key"));
        else {
            ImGui::TextDisabled("%s",tr("翻譯鍵","Translation Key"));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("choice/%s/%s",state.node.c_str(),state.value.value("id",pos).c_str());
        }
    }

    ImGui::Spacing();
    ImGui::TextUnformatted(tr("選項文字","Choice text"));
    ui::inputTextMultiline("##choiceText",state.value["text"].get_ref<std::string&>(),{-1,75*dpi});
    observe("text");
    const auto next=graph.destination(state.value);
    ImGui::TextColored(theme.accent,"%s",destination(state.value).c_str());
    if (!next.empty()) {
        const auto& target=doc.at("nodes").at(graph.find(next)-1);
        ImGui::SameLine();
        ImGui::TextDisabled(" / %s",graph.inputs(target).size()>1 ? state.value.value("input",graph.inputs(target).front().id).c_str() : story::label("In","輸入"));
    }
    ImGui::TextDisabled("%s",tr("在畫布拖動出口連接或改向","Drag the output on the canvas to connect or redirect."));
    observe("route");
    ImGui::Spacing();
    const bool columns=ImGui::GetContentRegionAvail().x>=500*dpi;
    static const auto empty=Json::object();
    const auto& variables=doc.contains("variables") ? doc.at("variables") : empty;
    if (variables.size()>8) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.54F);
        ui::inputText(tr("查找變數","Find variable"),state.variableSearch);
        observe("variables.search");
    }
    const auto rules=[&](bool conditions) {
        ImGui::SeparatorText(conditions ? tr("顯示條件","Visible when") : tr("選擇後賦值","On selection"));
        ImGui::TextDisabled("%s",conditions ? tr("勾選的條件必須全部滿足","All enabled conditions must match")
                                           : tr("在進入目標之前執行","Apply before entering the destination"));
        ImGui::Spacing();
        story::editExpressions(context,state.value,variables,conditions,dpi,"",observe,state.variableSearch);
    };
    if (columns) {
        if (ImGui::BeginTable("conditions",2,ImGuiTableFlags_SizingStretchSame|ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableNextColumn();rules(true);
            ImGui::TableNextColumn();rules(false);
            ImGui::EndTable();
        }
    } else {
        rules(true);
        ImGui::Spacing();
        rules(false);
    }
}

template<class Observe>
void drawSelection(const EditorContext& context,Draft& state,const Json& doc,const story::GraphView& graph,float dpi,Observe observe) {
    if (!state.selected()) {
        ImGui::TextDisabled("%s",tr("沒有匹配項。請調整查找內容。","No matching choices. Change your search."));
        return;
    }
    ImGui::PushID(static_cast<int>(state.index));
    if (!state.adding()) {
        ImGui::BeginDisabled(state.changed() || state.removing || state.count<2);
        ImGui::SetNextItemWidth(128*dpi);
        ImGui::InputInt(tr("移至第幾項","Move to position"),&state.position,0,0);
        observe("position");
        ImGui::EndDisabled();
        const auto* remove=tr("刪除選項","Remove choice");
        ui::nextToolbarItem(ui::buttonWidth(remove));
        if (ui::button(remove,{ui::ButtonVariant::Danger,false,state.pending()})) state.removing=true;
        observe("remove");
        ImGui::Separator();
    }
    ImGui::BeginDisabled(state.moving() || state.removing);
    drawFields(context,state,doc,graph,dpi,observe);
    ImGui::EndDisabled();
    ImGui::PopID();
}
} // namespace

void story::drawChoices(const NodeEdit& ctx,std::shared_ptr<ChoiceDraft>& dialog,const GraphView& graph,
                        const Json& doc,const Json& node,bool idle) {
    static const auto empty=Json::array();
    const auto& rows=node.contains("choices") ? node.at("choices") : empty;
    const auto limit=doc.value("choiceSlots",512u);
    const auto* title=tr("選項與分支###StoryChoices","Choices and branches###StoryChoices");
    const auto label=std::string(tr("編輯選項  ","Choices  "))+std::to_string(rows.size());
    const auto observe=[&](const std::string& id){ ctx.ui.observe("story.choice."+id); };
    ui::nextToolbarItem(ui::buttonWidth(label.c_str()));
    const bool unavailable=node.contains("command") || (!graph.standalone() && node.value("ending",false)) || limit==0;
    if (ui::button(label.c_str(),{ui::ButtonVariant::Default,false,!idle || unavailable})) {
        dialog=std::make_shared<Draft>();
        auto& state=*dialog;
        state.node=ctx.id;
        state.generation=ctx.revision;
        state.select(rows,0);
        state.filter(rows);
        ImGui::OpenPopup(title);
    }
    observe("open");
    if (unavailable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s",tr("檢查結局標記和專案的選項上限。","Check the ending flag and choice limit."));
    if (!dialog || !ImGui::IsPopupOpen(title)) return;
    auto& state=*dialog;
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(1160*ctx.ui.dpi,display.x*.94F),std::min(654*ctx.ui.dpi,display.y*.91F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({display.x*.5F,display.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return;
    const auto theme=ui::ThemeTokens::dark();
    const bool stale=state.generation!=ctx.revision || state.node!=ctx.id;
    ImGui::TextColored(theme.accent,"%s    /    %s",graph.section(graph.find(state.node)).c_str(),state.node.c_str());
    ImGui::Separator();
    if (stale) {
        ImGui::TextWrapped("%s",tr("劇本已經更新。關閉後重新選擇要編輯的選項。",
                                  "The story has changed. Close this window and select the choice again."));
        if (ui::button(tr("關閉","Close"))) ImGui::CloseCurrentPopup();
        observe("cancel");
        ImGui::EndPopup();
        return;
    }
    const auto room=ImGui::GetContentRegionAvail();
    const auto height=std::max(125*ctx.ui.dpi,room.y-82*ctx.ui.dpi);
    ImGui::BeginChild("options",{std::min(350*ctx.ui.dpi,room.x*.33F),height});
    drawList(state,rows,limit,ctx.ui.dpi,observe);
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("details",{0,height},ImGuiChildFlags_Borders);
    drawSelection(ctx.session.context(),state,doc,graph,ctx.ui.dpi,observe);
    ImGui::EndChild();

    ImGui::Separator();
    const bool validPosition=state.position>0 && static_cast<std::size_t>(state.position)<=state.count;
    const bool validValue=!state.value.at("text").get_ref<const std::string&>().empty();
    const bool invalid=state.moving() ? !validPosition : !state.removing && !validValue;
    const bool applyLocked=!state.selected() || !state.pending() || invalid || !idle;
    if (state.removing)
        ImGui::TextColored(theme.warning,tr("將刪除第 %zu 項，確認後可以復原。","Remove choice %zu? You can undo this change."),state.index+1);
    else if (state.moving() && !validPosition)
        ImGui::TextColored(theme.warning,tr("請輸入 1 至 %zu 之間的位置。","Select a position from 1 to %zu."),state.count);
    else if (state.moving())
        ImGui::TextColored(theme.accent,tr("第 %zu 項將移到第 %d 項。","Move choice %zu to position %d."),state.index+1,state.position);
    else if (!state.message.empty())
        ImGui::TextColored(theme.error,"%s",state.message.c_str());
    else if (invalid)
        ImGui::TextColored(theme.warning,"%s",tr("請輸入選項文字。","Enter choice text."));
    else if (state.pending())
        ImGui::TextDisabled("%s",tr("更改尚未寫入。應用或重置後可以切換選項。","Apply or reset this draft before switching choices."));
    else ImGui::TextDisabled("%s",tr("序號按原稿排列。游戲中僅顯示符合條件的選項。","Positions follow the source. Only available choices appear in the game."));

    const auto* apply=state.removing ? tr("確認刪除","Confirm removal") : state.moving() ? tr("確認移動","Move choice")
                       : state.adding() ? tr("添加選項","Add choice") : tr("應用更改","Apply changes");
    if (ui::button(apply,{state.removing ? ui::ButtonVariant::Danger : ui::ButtonVariant::Primary,false,
                         applyLocked})) {
        const auto changed=state.adding()
            ? ctx.session.edit("story.graph.add-choice",{{"node",ctx.id},{"index",state.index},
                               {"value",state.value},{"generation",state.generation}})
            : ctx.session.edit("story.choice.edit",state.request(rows));
        if (changed) {
            ctx.revision=0;
            ctx.error.clear();
            ImGui::CloseCurrentPopup();
        } else state.message=ctx.session.lastError();
    }
    observe("apply");
    ImGui::SameLine();
    if (ui::button(tr("重置","Reset"),{ui::ButtonVariant::Default,false,!state.pending() && state.message.empty()}))
        state.select(rows,state.adding() && !state.visible.empty() ? state.visible.front() :
                          state.index<rows.size() ? state.index : 0);
    observe("reset");
    ImGui::SameLine();
    if (ui::button(tr("取消","Cancel")) || (ImGui::IsKeyPressed(ImGuiKey_Escape) &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput))
        ImGui::CloseCurrentPopup();
    observe("cancel");
    ImGui::EndPopup();
}
} // namespace azurerender
#endif
