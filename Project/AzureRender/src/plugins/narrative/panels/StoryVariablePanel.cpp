#include "StoryWritingTools.hpp"
#include "StoryControls.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "plugins/narrative/panels/StoryExpressionControls.hpp"
#include "plugins/narrative/panels/StoryGraphView.hpp"
#include "plugins/narrative/panels/StoryListItem.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <cmath>
#include <charconv>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
namespace story {
// Keep a single draft separate from the document. Only opening the window,
// turning a reference page or confirming removal needs a fresh index.
struct VariableDraft {
    using Json=nlohmann::json;
    std::string source, name, search, entrySearch, message;
    std::uint64_t generation=0;
    std::size_t pageSize=0, offset=0;
    Json catalog, page, original, value;
    Json initialSet, entry;
    bool creating=false, removing=false, assigning=false;
    std::vector<std::string> visible;

    bool pending() const {
        if (assigning) return entry.contains("set") ? entry.at("set")!=initialSet : !initialSet.empty();
        return creating || removing || original!=value;
    }
    void select(const Json& variables, const std::string& id) {
        creating=removing=false;
        name=id;
        offset=0;
        page=nullptr;
        original=value=name.empty() ? Json{} : variables.at(name);
        message.clear();
    }
    void filter(const Json& variables) {
        visible.clear();
        for (const auto& item : variables.items())
            if (item.key().find(search)!=std::string::npos) visible.push_back(item.key());
        select(variables,visible.empty() ? "" : visible.front());
    }
    void reset(const Json& variables) {
        if (assigning) {
            entry=Json::object();
            if (!initialSet.empty()) entry["set"]=initialSet;
            message.clear();
        } else if (creating) filter(variables);
        else select(variables,name);
    }
    bool submit(EditorSession& session) {
        const auto op=assigning ? "story.node.assign" : removing ? "variable-remove" : "variable-set";
        Json args;
        if (assigning) {
            args={{"node",source},{"expected",initialSet},{"value",entry.value("set",Json::object())}};
        } else {
            args={{"id",name}};
            if (creating) args["create"]=true;
            else args["expected"]=original;
            if (!removing) args["value"]=value;
        }
        if (session.edit(op,args)) return true;
        message=session.lastError();
        return false;
    }
};
} // namespace story
namespace {
using Draft=story::VariableDraft;
using Json=nlohmann::json;
using Kind=ui::ButtonVariant;
using story::PropertyTable;
using story::hint;
using story::label;

const char* finishVariable() {
    return label("Apply or reset the current changes first.","請先套用或重設目前的變更。");
}

const char* kind(const Json& v) {
    return v.is_number() ? label("Number","數值") : v.is_boolean() ? label("Boolean","布林值") : label("Text","文字");
}
std::string summary(const Json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_boolean()) return v.get<bool>() ? label("True","真") : label("False","假");
    return v.dump();
}

template<class Observe>
void drawCatalog(Draft& s,const Json& vars,float dpi,Observe observe) {
    const bool pending=s.pending();
    ui::ScopedDisabled lock(pending);
    bool changed=false;
    {
        PropertyTable filter("##variable-filter");
        filter.row(label("Search","搜尋"),[&] {
            changed=ui::inputText("##search",s.search);
            observe("search");
            hint(pending ? finishVariable() : label("Filter variables by name.","依名稱篩選變數。"));
        });
    }
    if (changed) {
        s.filter(vars);
        ImGui::SetNextWindowScroll({0,0});
    }
    const float height=std::max(50*dpi,ImGui::GetContentRegionAvail().y-ImGui::GetFrameHeightWithSpacing());
    ImGui::BeginChild("catalog",{0,height},ImGuiChildFlags_Borders);
    if (s.visible.empty()) ImGui::TextDisabled("%s",label("No matching variables.","找不到相符的變數。"));
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(s.visible.size()),story::itemPitch(dpi));
    while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
        const auto& name=s.visible[i];
        const auto& value=vars.at(name);
        const auto n=s.catalog.at("variables").at(name).at("total").dump();
        const auto detail=std::string(kind(value))+"    "+n+label(" references"," 處參照");
        if (story::listItem(i,!s.creating && s.name==name,name+"   =   "+summary(value),detail,dpi))
            s.select(vars,name);
        observe("row."+name);
        hint(pending ? finishVariable() : label("Inspect this variable and its references.","檢視這個變數的初始值與參照位置。"));
    }
    ImGui::EndChild();
    if (ui::button(label("+ Add Variable","+ 新增變數"),{Kind::Default,false,vars.size()>=256,pending ? finishVariable() :
            vars.size()>=256 ? label("The story has reached the 256-variable limit.","此故事已達 256 個變數的上限。") :
            label("Create a variable and set its initial value.","新增變數並設定初始值。")})) {
        s.select(vars,"");
        s.creating=true;
        s.value=0;
    }
    observe("add");
    ui::nextToolbarItem(72*dpi);
    ImGui::TextDisabled("%zu / 256",vars.size());
}

template<class Observe>
void editInitial(const EditorContext& context,Draft& s,float dpi,Observe observe) {
    PropertyTable fields("##variable-fields");
    fields.row(label("Name","名稱"),[&] {
        if (s.creating) {
            ui::inputText("##name",s.name);
            observe("name");
            hint(label("Use up to 64 letters, numbers, underscores or hyphens.","限 64 個英文字母、數字、底線或連字號。"));
            return;
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s",s.name.c_str());
        const bool used=s.catalog.at("variables").at(s.name).at("total")!=0;
        const bool incomplete=!s.catalog.at("complete").get<bool>();
        const auto* remove=label("Remove Variable","移除變數");
        ui::nextToolbarItem(ui::buttonWidth(remove));
        const auto* tip=s.pending() ? finishVariable() : used ? label("Remove all references first.","請先移除所有參照。") :
            incomplete ? label("Check the story and its translations before removing variables.","請先檢查故事與譯文，再移除變數。") :
            label("Review this removal before applying it.","確認後才會移除此變數。");
        if (ui::button(remove,{Kind::Toolbar,false,s.pending() || used || incomplete,tip})) s.removing=true;
        observe("remove");
    });
    fields.row(label("Type","類型"),[&] {
        if (!s.creating) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(kind(s.value));
            return;
        }
        const auto choose=[&](const char* id,int part,Json initial,const char* tip) {
            const bool selected=s.value.type()==initial.type() || (s.value.is_number() && initial.is_number());
            if (part) ImGui::SameLine(0,0);
            if (ui::segmentButton(kind(initial),part,3,selected) && !selected) s.value=std::move(initial);
            observe(id);
            hint(tip);
        };
        choose("number",0,0,label("Store a whole or decimal number.","儲存整數或小數。"));
        choose("boolean",1,false,label("Store a true or false value.","儲存真或假。"));
        choose("text",2,"",label("Store text or a reference to an asset.","儲存文字或資產參照。"));
    });
    fields.row(label("Initial Value","初始值"),[&] {
        ui::ScopedDisabled lock(s.removing);
        if (s.value.is_number()) {
            double number=s.value.get<double>();
            if (ImGui::InputDouble("##number",&number,0,0,"%.17g") && std::isfinite(number)) s.value=number;
        } else if (s.value.is_boolean()) {
            bool enabled=s.value.get<bool>();
            if (ImGui::Checkbox("##boolean",&enabled)) s.value=enabled;
        } else {
            auto& text=s.value.get_ref<std::string&>();
            const auto initial=s.original.is_string() ? s.original.get<std::string>() : "";
            if (!story::resourceChoice(context,s.name,initial,text,[&](const auto& option){observe("initial."+option);}))
                ui::inputTextMultiline("##text",text,{-1,60*dpi});
        }
        observe("initial");
        if (s.removing) hint(finishVariable());
        else if (s.value.is_boolean()) hint(label("Checked means true. Unchecked means false.","勾選為真，取消勾選為假。"));
    });
}

// The checker exposes zero-based paths. Show the same ordinal that a
// writer sees in the branch editor and retain the exact path on hover.
std::string describeField(const std::string& field) {
    if (field=="text") return label("Dialogue","對話");
    if (field.compare(0,8,"choices[")==0) {
        std::size_t index=0;
        const auto end=field.find(']',8);
        if (end!=std::string::npos && end+2<field.size()) {
            const auto parsed=std::from_chars(field.data()+8,field.data()+end,index);
            if (parsed.ec==std::errc{} && parsed.ptr==field.data()+end) {
                const auto first=end+2;
                const auto* title=field.compare(first,5,"when.")==0 ? label("Condition","條件") :
                                  field.compare(first,4,"set.")==0 ? label("Assignment","賦值") : label("Text","文字");
                return label("Choice ","選項 ")+std::to_string(index+1)+"    "+title;
            }
        }
    }
    if (field.compare(0,5,"line/")==0 || field.compare(0,7,"choice/")==0)
        return label("Translation    ","譯文    ")+field;
    if (field.compare(0,4,"set.")==0) return label("On Entry","進入本句時賦值");
    return field;
}

template<class Observe>
std::string drawSites(Draft& s,EditorSession& session,const story::GraphView& graph,float dpi,Observe observe) {
    const auto& info=s.catalog.at("variables").at(s.name);
    const auto total=info.at("total").get<std::size_t>();
    ImGui::Spacing();
    ImGui::SeparatorText(label("References","參照位置"));
    ImGui::Text(label("%zu sites    %zu reads    %zu writes","共 %zu 處    讀取 %zu    寫入 %zu"),
                total,info.at("reads").get<std::size_t>(),info.at("writes").get<std::size_t>());
    if (!total) {
        ui::statusText(label("No references found in this story or its translations.","故事與譯文中沒有參照此變數。"),
                       ui::StatusKind::Neutral);
        return {};
    }
    std::string target;
    const bool pending=s.pending();
    ui::ScopedDisabled lock(pending);
    auto offset=s.offset;
    if (total>s.pageSize) {
        ui::nextToolbarItem(220*dpi);
        if (ui::button(label("Previous","上一頁"),{Kind::Default,false,!offset,pending ? finishVariable() :
                !offset ? label("This is the first page.","目前是第一頁。") :
                label("Show the previous page of references.","顯示上一頁的參照位置。")})) offset-=s.pageSize;
        observe("prev");
        ImGui::SameLine();
        ImGui::TextDisabled("%zu / %zu",s.offset/s.pageSize+1,(total+s.pageSize-1)/s.pageSize);
        ImGui::SameLine();
        const bool last=s.offset+s.pageSize>=total;
        if (ui::button(label("Next","下一頁"),{Kind::Default,false,last,pending ? finishVariable() :
                last ? label("This is the last page.","目前是最後一頁。") :
                label("Show the next page of references.","顯示下一頁的參照位置。")})) offset+=s.pageSize;
        observe("next");
    }
    if (offset!=s.offset) {
        if (!offset) { s.offset=0; s.page=nullptr; }
        else {
            auto result=session.edit("story.variable.references",{{"id",s.name},{"offset",offset}});
            if (!result) s.message=session.lastError();
            else if (!result.value.at("complete").get<bool>() ||
                     result.value.at("variables").at(s.name).at("total")!=total)
                s.message=label("References changed. Reopen Variables.","參照已變更，請重新開啟變數視窗。");
            else {
                s.page=std::move(result.value.at("variables").at(s.name).at("sites"));
                s.offset=offset;
            }
        }
        ImGui::SetNextWindowScroll({0,0});
    }
    const auto& sites=s.offset ? s.page : info.at("sites");
    ImGui::BeginChild("sites",{0,0},ImGuiChildFlags_Borders);
    auto index=s.offset;
    for (const auto& site : sites) {
        const auto& node=site.at("node").get_ref<const std::string&>();
        const auto& file=site.at("file").get_ref<const std::string&>();
        const bool read=site.at("read"),write=site.at("write");
        const auto* mode=read && write ? label("Read and Write","讀寫") : write ? label("Write","寫入") : label("Read","讀取");
        const auto location=node.empty() ? label("Global","全域") : node;
        const auto& field=site.at("field").get_ref<const std::string&>();
        const auto title=std::string(mode)+"    "+location+"    /    "+describeField(field);
        const auto detail=graph.section(graph.find(node))+"    "+file;
        ++index;
        ui::ScopedDisabled global(node.empty());
        if (story::listItem(static_cast<int>(index),false,title,detail,dpi)) target=node;
        observe("site."+std::to_string(index));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s\n%s\n%s",field.c_str(),file.c_str(),pending ? finishVariable() : node.empty() ?
                label("This reference is outside a story node.","這個參照位於故事節點之外。") :
                label("Click to go to this line.","按一下即可前往這句對話。"));
    }
    ImGui::EndChild();
    return target;
}

const char* invalidValue(const Draft& s,const Json& vars) {
    if (s.assigning || s.removing || !s.pending()) return nullptr;
    if (s.creating && (s.name.empty() || s.name.size()>64 ||
        s.name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos))
        return label("Use 1 to 64 letters, numbers, underscores or hyphens.","請使用 1 至 64 個英文字母、數字、底線或連字號。");
    if (s.creating && vars.contains(s.name)) return label("This name is already in use.","此名稱已被使用。");
    if (s.value.is_string() && s.value.get_ref<const std::string&>().size()>4096)
        return label("Initial text cannot exceed 4,096 bytes.","初始文字最多為 4,096 位元組。");
    if (s.value.is_number() && std::abs(s.value.get<double>())>9007199254740991.)
        return label("Value exceeds the supported range.","數值過大，無法精確儲存。");
    return nullptr;
}
} // namespace

std::string story::drawVariables(const NodeEdit& ctx,std::shared_ptr<VariableDraft>& dialog,const GraphView& graph,
                                 const Json& doc,const Json& node,bool idle,bool open) {
    static const auto empty=Json::object();
    const auto& vars=doc.contains("variables") ? doc.at("variables") : empty;
    const auto* title=label("Variables and Assignments###Variables","故事變數與賦值###Variables");
    const auto observe=[&](const std::string& key){ ctx.ui.observe("story.variable."+key); };
    if (open && idle) {
        auto scan=ctx.session.edit("story.variable.references");
        if (scan) {
            dialog=std::make_shared<Draft>();
            auto& s=*dialog;
            s.source=ctx.id;
            s.generation=ctx.revision;
            s.catalog=std::move(scan.value);
            s.pageSize=s.catalog.at("pageSize");
            s.filter(vars);
            s.initialSet=node.value("set",empty);
            s.entry=Json::object();
            if (!s.initialSet.empty()) s.entry["set"]=s.initialSet;
            ImGui::OpenPopup(title);
        } else ctx.error=ctx.session.lastError();
    }
    if (!dialog || !ImGui::IsPopupOpen(title)) return {};
    auto& s=*dialog;
    const auto size=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSizeConstraints({std::min(620*ctx.ui.dpi,size.x*.92F),std::min(380*ctx.ui.dpi,size.y*.90F)},size);
    ImGui::SetNextWindowSize({std::min(1030*ctx.ui.dpi,size.x*.92F),std::min(623*ctx.ui.dpi,size.y*.90F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({size.x*.5F,size.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return {};
    if (s.generation!=ctx.revision || s.source!=ctx.id) {
        const auto* changed=label("The story changed. Reopen Variables to continue.","故事已更新，請重新開啟變數視窗。");
        ImGui::TextWrapped("%s",changed);
        if (ui::button(label("Close","關閉"),{Kind::Default,false,false,changed})) ImGui::CloseCurrentPopup();
        observe("cancel");
        ImGui::EndPopup();
        return {};
    }

    const auto theme=ui::ThemeTokens::dark();
    if (ui::button(label("Defaults and References","初始值與參照"),{Kind::Toolbar,!s.assigning,s.pending(),s.pending() ?
            finishVariable() : label("Edit initial values and find where each variable is used.","編輯初始值並查詢變數的參照位置。")}))
        s.assigning=false;
    observe("defaults");
    ImGui::SameLine();
    if (ui::button(label("On Entry","進入本句時賦值"),{Kind::Toolbar,s.assigning,s.pending() || vars.empty(),
            s.pending() ? finishVariable() : vars.empty() ? label("Create a variable first.","請先新增變數。") :
            label("Set variables when this line begins.","設定進入本句時要寫入的變數。")}))
        s.assigning=true;
    observe("entry");
    ui::nextToolbarItem(225*ctx.ui.dpi);
    ImGui::TextColored(theme.accent,"%s    /    %s",graph.section(graph.find(s.source)).c_str(),s.source.c_str());
    ImGui::Separator();
    const auto room=ImGui::GetContentRegionAvail();
    const auto height=std::max(126*ctx.ui.dpi,room.y-82*ctx.ui.dpi);
    std::string located;
    if (s.assigning) {
        ImGui::BeginChild("onEntry",{0,height},ImGuiChildFlags_Borders);
        {
            PropertyTable entry("##entry-fields");
            entry.row(label("Dialogue","對話"),[&] {
                ImGui::BeginChild("line",{0,50*ctx.ui.dpi});
                ImGui::TextWrapped("%s",node.value("text",std::string{}).c_str());
                ImGui::EndChild();
            });
            entry.row(label("Find Variable","搜尋變數"),[&] {
                ui::inputText("##search",s.entrySearch);
                observe("entry.search");
                hint(label("Filter assignments by variable name.","依變數名稱篩選賦值清單。"));
            });
        }
        ui::statusText(label("Run once on entry. Returning or loading restores saved values.",
                             "每次進入時執行一次，回退與讀檔時還原數值。"),ui::StatusKind::Neutral);
        ImGui::Separator();
        story::editExpressions(ctx.session.context(),s.entry,vars,false,ctx.ui.dpi,"",observe,s.entrySearch);
        ImGui::EndChild();
    } else {
        ImGui::BeginChild("variables",{std::min(314*ctx.ui.dpi,room.x*.33F),height});
        drawCatalog(s,vars,ctx.ui.dpi,observe);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("details",{0,height},ImGuiChildFlags_Borders);
        ImGui::PushID(s.creating ? "##create" : s.name.c_str());
        if (s.creating || !s.name.empty()) {
            editInitial(ctx.session.context(),s,ctx.ui.dpi,observe);
            if (!s.creating) located=drawSites(s,ctx.session,graph,ctx.ui.dpi,observe);
        } else ImGui::TextDisabled("%s",label("Find a variable or create one.","搜尋變數或新增變數。"));
        ImGui::PopID();
        ImGui::EndChild();
    }
    ImGui::Separator();
    const auto* warning=invalidValue(s,vars);
    if (!s.message.empty()) ui::statusText(story::message(s.message),ui::StatusKind::Error);
    else if (warning) ui::statusText(warning,ui::StatusKind::Warning);
    else if (!s.catalog.at("complete").get<bool>())
        ui::statusText(label("Check the story and its translations before removing variables.",
                             "參照不完整，請先檢查故事與譯文，再移除變數。"),ui::StatusKind::Error);
    else if (s.removing)
        ImGui::TextColored(theme.warning,label("Remove %s and update the save revision?","要移除 %s 並更新存檔版本嗎？"),s.name.c_str());
    else if (s.assigning)
        ui::statusText(label("Check a variable to assign it. Uncheck it to remove the assignment.",
                             "勾選變數即可設定賦值，取消勾選即可移除賦值。"),ui::StatusKind::Neutral);
    else if (s.pending())
        ui::statusText(label("Changing variables or their initial values prevents older saves from loading.",
                             "變更變數或初始值後，舊版存檔將無法載入。"),ui::StatusKind::Warning);
    else ui::statusText(label("Click a reference to open its node. Check external scripts before removing a variable.",
                              "按一下參照即可前往節點。移除變數前請先檢查外部指令碼。"),ui::StatusKind::Neutral);
    const auto* submit=s.removing ? label("Confirm Removal","確認移除") : s.creating ? label("Create Variable","建立變數") :
                       s.assigning ? label("Apply Assignments","套用賦值") : label("Apply Value","套用初始值");
    const auto* tip=!idle ? label("Finish the current edit or preview first.","請先結束目前的編輯或預覽。") :
        warning ? warning : !s.pending() ? label("There are no changes to apply.","沒有可套用的變更。") :
        label("Apply these changes to the story and close the window.","將變更套用到故事並關閉視窗。");
    if (ui::button(submit,{s.removing ? Kind::Danger : Kind::Primary,false,!idle || !s.pending() || warning,tip}) &&
        s.submit(ctx.session)) {
        ctx.revision=0;
        ctx.error.clear();
        ImGui::CloseCurrentPopup();
    }
    observe("apply");
    ImGui::SameLine();
    const bool reset=s.pending() || !s.message.empty();
    if (ui::button(label("Reset","重設"),{Kind::Default,false,!reset,reset ?
            label("Restore the original values and assignments.","還原原有數值與賦值設定。") :
            label("There are no changes to reset.","沒有可重設的變更。")})) s.reset(vars);
    observe("reset");
    ImGui::SameLine();
    if (ui::button(label("Cancel","取消"),{Kind::Default,false,false,
            label("Close without changing variables or assignments.","關閉視窗並保留原有變數與賦值。")}) ||
        !located.empty() || (ImGui::IsKeyPressed(ImGuiKey_Escape) &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput))
        ImGui::CloseCurrentPopup();
    observe("cancel");
    ImGui::EndPopup();
    return located;
}
} // namespace azurerender
#endif
