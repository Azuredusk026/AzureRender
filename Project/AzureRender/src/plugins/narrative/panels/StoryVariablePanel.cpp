#include "StoryWritingTools.hpp"
#include "StoryLabels.hpp"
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
const char* tr(const char* zh,const char* en) {
    return story::label(en,zh);
}
const char* kind(const Json& v) {
    return v.is_number() ? tr("數值","Number") : v.is_boolean() ? tr("布爾值","Boolean") : tr("文字","Text");
}
std::string summary(const Json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_boolean()) return v.get<bool>() ? tr("真","True") : tr("假","False");
    return v.dump();
}

template<class Observe>
void drawCatalog(Draft& s,const Json& vars,float dpi,Observe observe) {
    ImGui::BeginDisabled(s.pending());
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.64F);
    const bool changed=ui::inputText(tr("查找變數","Find"),s.search);
    observe("search");
    if (changed) {
        s.filter(vars);
        ImGui::SetNextWindowScroll({0,0});
    }
    ImGui::BeginChild("catalog",{0,std::max(50*dpi,ImGui::GetContentRegionAvail().y-44*dpi)},ImGuiChildFlags_Borders);
    if (s.visible.empty()) ImGui::TextDisabled("%s",tr("沒有匹配的變數","No matching variables"));
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(s.visible.size()),story::itemPitch(dpi));
    while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
        const auto& name=s.visible[i];
        const auto& value=vars.at(name);
        const auto n=s.catalog.at("variables").at(name).at("total").dump();
        const auto label=std::string(kind(value))+"    "+n+tr(" 處引用"," references");
        if (story::listItem(i,!s.creating && s.name==name,name+"   =   "+summary(value),label,dpi))
            s.select(vars,name);
        observe("row."+name);
    }
    ImGui::EndChild();
    if (ui::button(tr("新增變數","Add variable"),{Kind::Default,false,vars.size()>=256})) {
        s.select(vars,"");
        s.creating=true;
        s.value=0;
    }
    observe("add");
    ImGui::SameLine();
    ImGui::TextDisabled("%zu / 256",vars.size());
    ImGui::EndDisabled();
}

template<class Observe>
void editInitial(const EditorContext& context,Draft& s,float dpi,Observe observe) {
    if (s.creating) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.65F);
        ui::inputText(tr("變數名","Name"),s.name);
        observe("name");
        ImGui::TextDisabled("%s",tr("使用英文字母、數字、下劃線或連字符，最多 64 字節。",
                                     "Letters A-Z or a-z, digits, _ and - only. Up to 64 bytes."));
        const auto choose=[&](const char* id,Json initial) {
            const bool selected=s.value.type()==initial.type() || (s.value.is_number() && initial.is_number());
            if (ImGui::RadioButton(kind(initial),selected)) s.value=std::move(initial);
            observe(id);
        };
        choose("number",0);
        ImGui::SameLine();
        choose("boolean",false);
        ImGui::SameLine();
        choose("text","");
    } else {
        const auto& info=s.catalog.at("variables").at(s.name);
        ImGui::TextColored(ui::ThemeTokens::dark().accent,"%s    /    %s",s.name.c_str(),kind(s.value));
        ImGui::SameLine();
        const bool used=info.at("total")!=0;
        const auto hint=used ? tr("先移除所有引用。","Remove all references first.") : "";
        if (ui::button(tr("刪除變數","Remove"),{Kind::Danger,false,
                      s.pending() || used || !s.catalog.at("complete").get<bool>(),hint})) s.removing=true;
        observe("remove");
    }
    ImGui::BeginDisabled(s.removing);
    ImGui::TextUnformatted(tr("開局初值","Initial value"));
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x,370*dpi));
    if (s.value.is_number()) {
        double number=s.value.get<double>();
        if (ImGui::InputDouble("##number",&number,0,0,"%.17g") && std::isfinite(number)) s.value=number;
    } else if (s.value.is_boolean()) {
        bool enabled=s.value.get<bool>();
        const auto caption=summary(s.value)+"###boolean";
        if (ImGui::Checkbox(caption.c_str(),&enabled)) s.value=enabled;
    } else {
        auto& text=s.value.get_ref<std::string&>();
        const auto initial=s.original.is_string() ? s.original.get<std::string>() : "";
        if (!story::resourceChoice(context,s.name,initial,text,[&](const auto& option){observe("initial."+option);}))
            ui::inputTextMultiline("##text",text,{-1,60*dpi});
    }
    observe("initial");
    ImGui::EndDisabled();
}

// The checker exposes zero-based paths. Show the same ordinal that a
// writer sees in the branch editor and retain the exact path on hover.
std::string describeField(const std::string& field) {
    if (field=="text") return tr("正文","Dialogue");
    if (field.compare(0,8,"choices[")==0) {
        std::size_t index=0;
        const auto end=field.find(']',8);
        if (end!=std::string::npos && end+2<field.size()) {
            const auto parsed=std::from_chars(field.data()+8,field.data()+end,index);
            if (parsed.ec==std::errc{} && parsed.ptr==field.data()+end) {
                const auto first=end+2;
                const auto* label=field.compare(first,5,"when.")==0 ? tr("條件","Condition") :
                                  field.compare(first,4,"set.")==0 ? tr("賦值","Assignment") :
                                                                  tr("正文","Text");
                return std::string(tr("選項 ","Choice "))+std::to_string(index+1)+"    "+label;
            }
        }
    }
    if (field.compare(0,5,"line/")==0 || field.compare(0,7,"choice/")==0)
        return std::string(tr("譯文    ","Translation    "))+field;
    if (field.compare(0,4,"set.")==0) return tr("進入本句時賦值","On entry");
    return field;
}

template<class Observe>
std::string drawSites(Draft& s,EditorSession& session,const story::GraphView& graph,float dpi,Observe observe) {
    const auto& info=s.catalog.at("variables").at(s.name);
    const auto total=info.at("total").get<std::size_t>();
    ImGui::Spacing();
    ImGui::SeparatorText(tr("引用位置","References"));
    ImGui::Text(tr("共 %zu 處    讀取 %zu    寫入 %zu","%zu sites    %zu reads    %zu writes"),
                total,info.at("reads").get<std::size_t>(),info.at("writes").get<std::size_t>());
    if (!total) {
        ImGui::TextDisabled("%s",tr("劇本和已掛載譯文中未發現引用。","No references found in this story and its translations."));
        return {};
    }
    std::string target;
    ImGui::BeginDisabled(s.pending());
    auto offset=s.offset;
    if (total>s.pageSize) {
        ui::nextToolbarItem(202*dpi);
        if (ui::button(tr("上一頁","Previous"),{Kind::Default,false,!offset})) offset-=s.pageSize;
        observe("prev");
        ImGui::SameLine();
        ImGui::TextDisabled("%zu / %zu",s.offset/s.pageSize+1,(total+s.pageSize-1)/s.pageSize);
        ImGui::SameLine();
        if (ui::button(tr("下一頁","Next"),{Kind::Default,false,s.offset+s.pageSize>=total})) offset+=s.pageSize;
        observe("next");
    }
    if (offset!=s.offset) {
        if (!offset) { s.offset=0; s.page=nullptr; }
        else {
            auto result=session.edit("story.variable.references",{{"id",s.name},{"offset",offset}});
            if (!result) s.message=session.lastError();
            else if (!result.value.at("complete").get<bool>() ||
                     result.value.at("variables").at(s.name).at("total")!=total)
                s.message=tr("引用已變化，請重新打開變數窗口。","References changed. Reopen this window.");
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
        const auto* mode=read && write ? tr("讀寫","Read/write") : write ? tr("寫入","Write") : tr("讀取","Read");
        const auto location=node.empty() ? tr("全局","Global") : node;
        const auto& field=site.at("field").get_ref<const std::string&>();
        const auto label=std::string(mode)+"    "+location+"    /    "+describeField(field);
        const auto detail=graph.section(graph.find(node))+"    "+file;
        ++index;
        ImGui::BeginDisabled(node.empty());
        if (story::listItem(static_cast<int>(index),false,label,detail,dpi)) target=node;
        observe("site."+std::to_string(index));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s\n%s",field.c_str(),file.c_str(),
                                                      tr("按一下定位到這句。","Click to go to this line."));
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
    ImGui::EndDisabled();
    return target;
}

const char* invalidValue(const Draft& s,const Json& vars) {
    if (s.assigning || s.removing || !s.pending()) return nullptr;
    if (s.creating && (s.name.empty() || s.name.size()>64 ||
        s.name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos))
        return tr("請輸入有效的變數名。","Enter a valid variable name.");
    if (s.creating && vars.contains(s.name)) return tr("該名稱已被使用。","This name is already in use.");
    if (s.value.is_string() && s.value.get_ref<const std::string&>().size()>4096)
        return tr("初值最多為 4,096 字節。","Initial text cannot exceed 4,096 bytes.");
    if (s.value.is_number() && std::abs(s.value.get<double>())>9007199254740991.)
        return tr("數值過大，無法精確儲存。","Value exceeds the supported range.");
    return nullptr;
}
} // namespace

std::string story::drawVariables(const NodeEdit& ctx,std::shared_ptr<VariableDraft>& dialog,const GraphView& graph,
                                 const Json& doc,const Json& node,bool idle) {
    static const auto empty=Json::object();
    const auto& vars=doc.contains("variables") ? doc.at("variables") : empty;
    const auto* label=tr("劇本變數","Variables");
    const auto* title=tr("劇本變數與賦值###Variables","Variables and assignments###Variables");
    const auto observe=[&](const std::string& key){ ctx.ui.observe("story.variable."+key); };
    ui::nextToolbarItem(ui::buttonWidth(label));
    if (ui::button(label,{Kind::Default,false,!idle})) {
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
    observe("open");
    if (!dialog || !ImGui::IsPopupOpen(title)) return {};
    auto& s=*dialog;
    const auto size=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(1030*ctx.ui.dpi,size.x*.92F),std::min(623*ctx.ui.dpi,size.y*.90F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({size.x*.5F,size.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return {};
    if (s.generation!=ctx.revision || s.source!=ctx.id) {
        ImGui::TextWrapped("%s",tr("劇本已經更新。關閉後重新選擇。","Story changed. Reopen this window."));
        if (ui::button(tr("關閉","Close"))) ImGui::CloseCurrentPopup();
        observe("cancel");
        ImGui::EndPopup();
        return {};
    }

    const auto theme=ui::ThemeTokens::dark();
    if (ui::button(tr("初值和引用","Defaults and references"),{Kind::Toolbar,!s.assigning,s.pending()}))
        s.assigning=false;
    observe("defaults");
    ImGui::SameLine();
    if (ui::button(tr("進入本句時賦值","On entry"),{Kind::Toolbar,s.assigning,s.pending() || vars.empty()}))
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
        ImGui::BeginChild("line",{0,50*ctx.ui.dpi});
        ImGui::TextWrapped("%s",node.value("text",std::string{}).c_str());
        ImGui::EndChild();
        ImGui::TextColored(theme.accent,"%s",tr("每次進入時執行一次。回退和讀檔恢復原值。",
                                              "Run once on entry. Returning or loading restores saved values."));
        ImGui::SetNextItemWidth(std::min(310*ctx.ui.dpi,room.x*.65F));
        ui::inputText(tr("查找變數","Find"),s.entrySearch);
        observe("entry.search");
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
        } else ImGui::TextDisabled("%s",tr("查找變數或新建聲明。","Find a variable or create one."));
        ImGui::PopID();
        ImGui::EndChild();
    }
    ImGui::Separator();
    const auto* warning=invalidValue(s,vars);
    if (!s.message.empty()) ImGui::TextColored(theme.error,"%s",s.message.c_str());
    else if (warning) ImGui::TextColored(theme.warning,"%s",warning);
    else if (!s.catalog.at("complete").get<bool>())
        ImGui::TextColored(theme.error,"%s",tr("引用不完整。請檢查劇本和譯文後再刪除。","Check the script and translations before removing variables."));
    else if (s.removing)
        ImGui::TextColored(theme.warning,tr("確認刪除 %s 并更新劇本修訂號？","Remove %s and update the save revision?"),s.name.c_str());
    else if (s.assigning)
        ImGui::TextDisabled("%s",tr("勾選要寫入的變數。取消勾選可移除賦值。","Enable a variable to assign it. Uncheck to remove its assignment."));
    else if (s.pending())
        ImGui::TextColored(theme.warning,"%s",tr("修改聲明或初值會更新劇本修訂號。舊版本的存檔將無法讀取。",
                                              "Changing declarations or defaults updates the save revision. Older saves will no longer load."));
    else ImGui::TextDisabled("%s",tr("按一下引用可定位到對應節點。刪除前還需核對外部腳本。",
                                      "Click a reference to jump. Check external scripts before deleting."));
    const auto* submit=s.removing ? tr("確認刪除","Confirm removal") : s.creating ? tr("創建變數","Create") :
                       s.assigning ? tr("應用賦值","Apply assignments") : tr("應用初值","Apply value");
    if (ui::button(submit,{s.removing ? Kind::Danger : Kind::Primary,false,!idle || !s.pending() || warning}) &&
        s.submit(ctx.session)) {
        ctx.revision=0;
        ctx.error.clear();
        ImGui::CloseCurrentPopup();
    }
    observe("apply");
    ImGui::SameLine();
    if (ui::button(tr("重置","Reset"),{Kind::Default,false,!s.pending() && s.message.empty()})) s.reset(vars);
    observe("reset");
    ImGui::SameLine();
    if (ui::button(tr("取消","Cancel")) || !located.empty() || (ImGui::IsKeyPressed(ImGuiKey_Escape) &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput))
        ImGui::CloseCurrentPopup();
    observe("cancel");
    ImGui::EndPopup();
    return located;
}
} // namespace azurerender
#endif
