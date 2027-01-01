#include "StoryWritingTools.hpp"
#include "StoryControls.hpp"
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
using Kind=ui::ButtonVariant;
using story::PropertyTable;
using story::hint;
using story::label;

const char* finishChoice() {
    return label("Apply or reset this draft before switching choices.","請先套用或重設草稿，再切換選項。");
}

std::string destination(const Json& row) {
    if (row.contains("link")) return label("Activity    ","活動    ")+row.at("link").get<std::string>();
    return row.value("next",label("Not connected","尚未連線"));
}

template<class Observe>
void drawList(Draft& state,const Json& rows,std::size_t limit,float dpi,Observe observe) {
    ImGui::TextDisabled(label("Choices  %zu / %zu","選項  %zu / %zu"),rows.size(),limit);
    bool changed=false;
    {
        PropertyTable filter("##choice-filter");
        filter.row(label("Search","搜尋"),[&] {
            ui::ScopedDisabled disabled(state.pending());
            changed=ui::inputText("##search",state.search);
            observe("search");
            hint(state.pending() ? finishChoice() : label("Find choices by position, text, ID or target.",
                                                          "依序號、文字、識別碼或目標搜尋選項。"));
        });
    }
    if (changed) {
        state.filter(rows);
        if (!state.visible.empty()) state.select(rows,state.visible.front());
        ImGui::SetNextWindowScroll({0,0});
    }
    const auto* add=label("+ Add Choice","+ 新增選項");
    const auto* duplicate=label("Duplicate","複製");
    const float width=ui::buttonWidth(add)+ImGui::GetStyle().ItemSpacing.x+ui::buttonWidth(duplicate);
    const float tools=(width<=ImGui::GetContentRegionAvail().x ? 1.F : 2.F)*ImGui::GetFrameHeightWithSpacing();
    ImGui::BeginChild("rows",{0,std::max(64*dpi,ImGui::GetContentRegionAvail().y-tools)},ImGuiChildFlags_Borders);
    ImGui::BeginDisabled(state.pending());
    if (state.visible.empty()) ImGui::TextDisabled("%s",rows.empty() ? label("Create the first choice.","建立第一個選項。")
                                                                    : label("No matching choices.","找不到相符的選項。"));
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(state.visible.size()),story::itemPitch(dpi));
    while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
        const auto index=state.visible[i];
        const auto& row=rows[index];
        const auto position=std::to_string(index+1);
        const auto title=position+"    "+row.at("text").get<std::string>();
        auto info=destination(row);
        if (row.contains("when") && !row.at("when").empty()) info+=label("    Conditional","    有條件");
        if (row.contains("set") && !row.at("set").empty()) info+=label("    Sets values","    設定變數");
        if (story::listItem(static_cast<int>(index),index==state.index,title,info,dpi))
            state.select(rows,index);
        observe("row."+position);
        hint(state.pending() ? finishChoice() : title.c_str());
    }
    ImGui::EndDisabled();
    ImGui::EndChild();
    const auto* reason=state.pending() ? finishChoice() : rows.size()>=limit ?
        label("This line has reached the choice limit.","此對話的選項數量已達上限。") : nullptr;
    if (ui::button(add,{Kind::Default,false,reason!=nullptr,reason ? reason :
            label("Append a blank choice. Connect its output on the graph.","在末尾新增空白選項，再於節點圖連接輸出。")}))
        state.select(rows,rows.size());
    observe("add");
    ui::nextToolbarItem(ui::buttonWidth(duplicate));
    if (ui::button(duplicate,{Kind::Default,false,reason || state.visible.empty(),reason ? reason :
            state.visible.empty() ? label("Select a choice to duplicate.","請先選取要複製的選項。") :
            label("Copy the text and rules into a new, unconnected choice.","將文字與規則複製到新的未連線選項。")}))
        state.select(rows,rows.size(),true);
    observe("duplicate");
    if (!state.search.empty() && ImGui::GetItemRectMax().x+80*dpi<=
        ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x) {
        ImGui::SameLine();
        ImGui::TextDisabled("%zu / %zu",state.visible.size(),rows.size());
    }
}

template<class Observe>
void drawFields(const EditorContext& context,Draft& state,const Json& doc,const story::GraphView& graph,float dpi,Observe observe) {
    static const auto empty=Json::object();
    const auto& variables=doc.contains("variables") ? doc.at("variables") : empty;
    const bool locked=state.moving() || state.removing;
    {
        PropertyTable fields("##choice-fields");
        if (!state.adding()) fields.row(label("Move to Position","移至序號"),[&] {
            const bool disabled=state.changed() || state.removing || state.count<2;
            ui::ScopedDisabled lock(disabled);
            ImGui::InputInt("##position",&state.position,0,0);
            observe("position");
            hint(state.count<2 ? label("Add another choice before reordering.","請先新增其他選項，再調整順序。") :
                 disabled ? finishChoice() : label("Enter a position starting at 1 to move this choice.",
                                                    "輸入從 1 開始的序號以移動此選項。"));
        });
        ui::ScopedDisabled lock(locked);
        fields.row(label("Choice Text","選項文字"),[&] {
            ui::inputTextMultiline("##choiceText",state.value["text"].get_ref<std::string&>(),{-1,75*dpi});
            observe("text");
            hint(locked ? finishChoice() : label("Text shown to the player for this choice.","玩家看到的選項文字。"));
        });
        fields.row(label("Target","目標"),[&] {
            auto route=destination(state.value);
            const auto next=graph.destination(state.value);
            if (!next.empty()) {
                const auto& target=doc.at("nodes").at(graph.find(next)-1);
                const auto& inputs=graph.inputs(target);
                route+="    /    ";
                route+=inputs.size()>1 ? state.value.value("input",inputs.front().id) : label("In","輸入");
            }
            ImGui::AlignTextToFramePadding();
            ImGui::TextWrapped("%s",route.c_str());
            observe("route");
            hint(label("Drag this output on the graph to connect it or change its target.",
                       "在節點圖上拖曳此輸出，以建立連線或變更目標。"));
        });
        if (variables.size()>8) fields.row(label("Find Variable","搜尋變數"),[&] {
            ui::inputText("##variables",state.variableSearch);
            observe("variables.search");
            hint(label("Filter the variable names in both rule lists.","依變數名稱篩選兩份規則清單。"));
        });
    }
    ui::ScopedDisabled lock(locked);
    const bool columns=ImGui::GetContentRegionAvail().x>=500*dpi;
    const auto rules=[&](bool conditions) {
        ImGui::SeparatorText(conditions ? label("Visible When","顯示條件") : label("On Selection","選取後賦值"));
        ui::statusText(conditions ? label("All enabled conditions must match.","所有勾選的條件都必須符合。") :
                                   label("Apply before entering the target node.","進入目標節點前執行。"),ui::StatusKind::Neutral);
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
        ui::statusText(label("No matching choices. Change your search.","找不到相符的選項，請調整搜尋條件。"),ui::StatusKind::Neutral);
        return;
    }
    ui::ScopedId index(static_cast<int>(state.index));
    const auto number=std::to_string(state.index+1);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ui::ThemeTokens::dark().accent,label("Choice %s","第 %s 項"),number.c_str());
    if (!graph.standalone()) {
        ImGui::SameLine();
        if (state.adding()) ImGui::TextDisabled("%s",label("Automatic translation key","自動產生翻譯鍵"));
        else {
            ImGui::TextDisabled("%s",label("Translation Key","翻譯鍵"));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("choice/%s/%s",state.node.c_str(),state.value.value("id",number).c_str());
        }
    }
    if (!state.adding()) {
        const auto* remove=label("Remove Choice","移除選項");
        ui::nextToolbarItem(ui::buttonWidth(remove));
        if (ui::button(remove,{Kind::Toolbar,false,state.pending(),state.pending() ? finishChoice() :
                label("Review this removal before applying it.","確認後才會移除此選項。")})) state.removing=true;
        observe("remove");
    }
    ImGui::Separator();
    drawFields(context,state,doc,graph,dpi,observe);
}
} // namespace

void story::drawChoices(const NodeEdit& ctx,std::shared_ptr<ChoiceDraft>& dialog,const GraphView& graph,
                        const Json& doc,const Json& node,bool idle,bool open) {
    static const auto empty=Json::array();
    const auto& rows=node.contains("choices") ? node.at("choices") : empty;
    const auto limit=doc.value("choiceSlots",512u);
    const auto* title=label("Choices and Branches###StoryChoices","選項與分支###StoryChoices");
    const auto observe=[&](const std::string& id){ ctx.ui.observe("story.choice."+id); };
    if (open && idle) {
        dialog=std::make_shared<Draft>();
        auto& state=*dialog;
        state.node=ctx.id;
        state.generation=ctx.revision;
        state.select(rows,0);
        state.filter(rows);
        ImGui::OpenPopup(title);
    }
    if (!dialog || !ImGui::IsPopupOpen(title)) return;
    auto& state=*dialog;
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSizeConstraints({std::min(680*ctx.ui.dpi,display.x*.94F),std::min(380*ctx.ui.dpi,display.y*.91F)},display);
    ImGui::SetNextWindowSize({std::min(1160*ctx.ui.dpi,display.x*.94F),std::min(654*ctx.ui.dpi,display.y*.91F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({display.x*.5F,display.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return;
    const auto theme=ui::ThemeTokens::dark();
    const bool stale=state.generation!=ctx.revision || state.node!=ctx.id;
    ImGui::TextColored(theme.accent,"%s    /    %s",graph.section(graph.find(state.node)).c_str(),state.node.c_str());
    ImGui::Separator();
    if (stale) {
        const auto* changed=label("The story has changed. Close this window and select the choice again.",
                                  "故事已更新，請關閉視窗後重新選取要編輯的選項。");
        ImGui::TextWrapped("%s",changed);
        if (ui::button(label("Close","關閉"),{Kind::Default,false,false,changed})) ImGui::CloseCurrentPopup();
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
    const auto* invalidReason=state.moving() ? label("Choose a position within the list.","請輸入清單範圍內的序號。") :
                                              label("Enter choice text.","請輸入選項文字。");
    if (state.removing)
        ImGui::TextColored(theme.warning,label("Remove choice %zu? You can undo this change.","要移除第 %zu 項嗎？此操作可復原。"),state.index+1);
    else if (state.moving() && !validPosition)
        ImGui::TextColored(theme.warning,label("Select a position from 1 to %zu.","請輸入 1 至 %zu 之間的序號。"),state.count);
    else if (state.moving())
        ImGui::TextColored(theme.accent,label("Move choice %zu to position %d.","將第 %zu 項移至第 %d 項。"),state.index+1,state.position);
    else if (!state.message.empty()) ui::statusText(story::message(state.message),ui::StatusKind::Error);
    else if (invalid) ui::statusText(invalidReason,ui::StatusKind::Warning);
    else ui::statusText(state.pending() ? finishChoice() :
        label("Only choices that meet all conditions appear in the game.","遊戲中只會顯示符合所有條件的選項。"),ui::StatusKind::Neutral);

    const auto* apply=state.removing ? label("Confirm Removal","確認移除") : state.moving() ? label("Move Choice","移動選項")
                       : state.adding() ? label("Add Choice","新增選項") : label("Apply Changes","套用變更");
    const auto* tip=!idle ? label("Finish the current edit or preview first.","請先結束目前的編輯或預覽。") :
        !state.selected() ? label("Select a choice first.","請先選取選項。") : invalid ? invalidReason :
        !state.pending() ? label("There are no changes to apply.","沒有可套用的變更。") :
        label("Apply this choice to the story and close the window.","將此選項的變更套用到故事並關閉視窗。");
    if (ui::button(apply,{state.removing ? Kind::Danger : Kind::Primary,false,applyLocked,tip})) {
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
    const bool reset=state.pending() || !state.message.empty();
    if (ui::button(label("Reset","重設"),{Kind::Default,false,!reset,reset ?
            label("Discard this draft and restore the original choice.","捨棄草稿並還原原始選項。") :
            label("There are no changes to reset.","沒有可重設的變更。")}))
        state.select(rows,state.adding() && !state.visible.empty() ? state.visible.front() :
                          state.index<rows.size() ? state.index : 0);
    observe("reset");
    ImGui::SameLine();
    if (ui::button(label("Cancel","取消"),{Kind::Default,false,false,
            label("Close without changing any choices.","關閉視窗並保留原有選項。")}) ||
        (ImGui::IsKeyPressed(ImGuiKey_Escape) &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput))
        ImGui::CloseCurrentPopup();
    observe("cancel");
    ImGui::EndPopup();
}
} // namespace azurerender
#endif
