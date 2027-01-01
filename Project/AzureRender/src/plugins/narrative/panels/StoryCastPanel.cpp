#include "StoryWritingTools.hpp"
#include "StoryLabels.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "StoryLineInspector.hpp"
#include "plugins/narrative/panels/StoryListItem.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
namespace story {
struct CastDraft {
    using Json=nlohmann::json;
    enum class Mode { Place, Replace, Remove, Copy, Expression };
    Mode mode=Mode::Place;
    std::uint64_t generation=0;
    std::string node, actor, from, expression, id, name, search, message;
    Json plan, mapping, placements;
    bool fresh=false;
    std::string tint;
    float x=0, y=0;

    const Json* placed(const std::string& key) const {
        for (const auto& row : placements) if (row.at("actor")==key) return &row;
        return nullptr;
    }
    void select(const std::string& key,const Json& cast,EditorSession& session) {
        actor=key;
        const auto& definition=cast.at(key);
        id=name=message="";
        x=y=0;
        mapping=Json::object();
        const auto* existing=placed(key);
        mode=existing ? Mode::Expression : Mode::Place;
        const auto& expressions=definition.at("expressions");
        expression=existing ? existing->at("expression").get<std::string>() : expressions.begin().key();
        if (!existing) {
            for (const auto& [face,variants] : expressions.items()) {
                if (std::all_of(variants.begin(),variants.end(),[](const auto& index){ return index==0; })) {
                    expression=face;
                    break;
                }
            }
        }
        from=placements.empty() ? "" : placements.front().at("actor").get<std::string>();
        auto result=session.edit("story.cast.plan",{{"source",key}});
        tint.clear();
        if (!result) { message=session.lastError(); plan=nullptr; fresh=false; }
        else {
            plan=std::move(result.value);
            fresh=!plan.at("canCopy").get<bool>();
        }
    }
    bool submit(const Json& cast,EditorSession& session) {
        const auto save=[&](const char* op,const Json& args) {
            if (session.edit(op,args)) return true;
            message=session.lastError();
            return false;
        };
        if (mode==Mode::Copy) {
            Json copy={{"source",actor},{"expected",cast.at(actor)},{"id",id},{"name",name}};
            if (fresh) {
                if (!tint.empty()) copy["tint"]=tint;
                return save("story.cast.instance",copy);
            }
            copy["mapping"]=mapping;
            return save("story.cast.copy",copy);
        }
        if (mode==Mode::Expression)
            return save("story.node.patch",{{"node",node},{"field","expression"},{"actor",actor},{"value",expression}});
        Json args={{"node",node},{"id",actor},{"expected",placements}};
        if (mode==Mode::Place) {
            args["action"]="add";
            args["expression"]=expression;
            args["offset"]={x,y};
        } else if (mode==Mode::Replace) {
            args["action"]="replace";
            args["from"]=from;
        } else args["action"]="remove";
        return save("story.cast.stage",args);
    }
};
} // namespace story

namespace {
using Json=nlohmann::json;
using Draft=story::CastDraft;
using Mode=Draft::Mode;
using Kind=ui::ButtonVariant;
const char* tr(const char* zh,const char* en) {
    return story::label(en,zh);
}

template<class Observe>
void drawRoster(Draft& s,const Json& cast,EditorSession& session,float dpi,Observe observe) {
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.72F);
    ui::inputText(tr("查找角色","Find"),s.search);
    observe("search");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",tr("按姓名或識別碼篩選","Filter by name or ID"));
    std::vector<std::string> visible;
    for (const auto& [id,actor] : cast.items())
        if (id.find(s.search)!=std::string::npos ||
            actor.at("name").get_ref<const std::string&>().find(s.search)!=std::string::npos)
            visible.push_back(id);
    ImGui::BeginChild("cast-list",{0,0},ImGuiChildFlags_Borders);
    ImGuiListClipper clip;
    clip.Begin(static_cast<int>(visible.size()),story::itemPitch(dpi));
    while (clip.Step()) for (int i=clip.DisplayStart;i<clip.DisplayEnd;++i) {
        const auto& key=visible[i];
        const auto label=cast.at(key).at("name").get<std::string>()+"    "+key;
        const auto* here=s.placed(key);
        const auto detail=here ? tr("本句出場    ","On stage    ")+here->at("expression").get<std::string>()
                               : std::string(tr("本句未出場","Off stage"));
        if (story::listItem(i,s.actor==key,label,detail,dpi) && s.actor!=key) s.select(key,cast,session);
        observe("row."+key);
    }
    if (visible.empty()) ImGui::TextDisabled("%s",tr("沒有匹配的角色","No matches"));
    ImGui::EndChild();
}

bool tintValue(const std::string& text,float* rgb=nullptr) {
    if (text.empty()) return true;
    if (text.size()!=7 || text.front()!='#') return false;
    unsigned value=0;
    const auto end=text.data()+text.size();
    const auto result=std::from_chars(text.data()+1,end,value,16);
    if (result.ec!=std::errc{} || result.ptr!=end) return false;
    if (rgb) for (int i=0;i<3;++i) rgb[i]=float((value>>(16-8*i))&255u)/255.F;
    return true;
}

template<class Observe>
void drawNewLayers(Draft& s,Observe observe) {
    const auto& plan=s.plan;
    const auto theme=ui::ThemeTokens::dark();
    const auto meter=[](unsigned current,unsigned extra,unsigned limit,const char* name) {
        const auto text=std::string(name)+"    "+std::to_string(current)+" + "+std::to_string(extra)+
                        "    /    "+std::to_string(limit);
        ImGui::ProgressBar(float(current+extra)/float(limit),{-1,0},text.c_str());
    };
    ImGui::TextWrapped("%s",tr("複製精靈并沿用圖片、法線和差分。場景與角色庫一起儲存，可一步復原。",
                                 "Copy sprites using the same images, normals and variants. Undo scene and cast together."));
    meter(plan.at("items"),static_cast<unsigned>(plan.at("requirements").size()),plan.at("itemLimit"),tr("圖層","Layers"));
    meter(plan.at("bindings"),plan.at("extraBindings"),plan.at("bindingLimit"),tr("圖像綁定","Image bindings"));
    if (!plan.at("canInstance").get<bool>()) {
        ImGui::TextColored(theme.warning,"%s",tr("僅支持精靈組，請核對圖層、綁定和角色容量。",
                                                "Check sprite type and available layer, binding and cast capacity."));
        return;
    }
    ImGui::Separator();
    ImGui::TextUnformatted(tr("整組色調（可選）","Group tint (optional)"));
    float rgb[]{1.F,1.F,1.F};
    tintValue(s.tint,rgb);
    if (ImGui::ColorEdit3("##tint-picker",rgb,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel)) {
        char hex[8];
        const auto channel=[](float v){return static_cast<unsigned>(std::lround(std::clamp(v,0.F,1.F)*255.F));};
        std::snprintf(hex,sizeof(hex),"#%02x%02x%02x",channel(rgb[0]),channel(rgb[1]),channel(rgb[2]));
        s.tint=hex;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.44F);
    ui::inputText("##hex",s.tint);
    observe("tint");
    ImGui::SameLine();
    if (ui::button(tr("保留原色","Original tints"))) s.tint.clear();
    observe("clearTint");
    ImGui::TextDisabled("%s",tr("按一下色塊或輸入 #RRGGBB。留空沿用每層原色。",
                                  "Pick a color or enter #RRGGBB. Leave empty to keep per-layer tints."));
}

template<class Observe>
void drawMapping(Draft& s,Observe observe) {
    const auto theme=ui::ThemeTokens::dark();
    if (!s.plan.is_object() || !s.plan.contains("requirements")) return;
    if (ui::button(tr("新建獨立圖層","New layers"),{Kind::Toolbar,s.fresh})) { s.fresh=true; s.message.clear(); }
    observe("fresh");
    ImGui::SameLine();
    if (ui::button(tr("分配已有圖層","Map existing"),{Kind::Toolbar,!s.fresh})) { s.fresh=false; s.message.clear(); }
    observe("existing");
    const bool fits=s.fresh || s.plan.at("canCopy").get<bool>();
    if (fits) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.36F);
        ui::inputText(tr("新識別碼","New ID"),s.id);
        observe("id");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.7F);
        ui::inputText(tr("姓名","Name"),s.name);
        observe("copy.name");
        if (s.fresh) { drawNewLayers(s,observe); return; }
        ImGui::TextWrapped("%s",tr("核對圖片和差分順序。所選圖層將由新角色獨占。",
                                     "Check artwork and variant order. The new actor will own these layers."));
    } else {
        ImGui::TextColored(theme.warning,"%s",tr("目前場景沒有足夠的獨立圖層或角色名額。",
                                                  "Insufficient free sprite layers or cast capacity."));
        ImGui::TextWrapped("%s",tr("使用「新建獨立圖層」復用圖片，或準備另一組有對應差分的精靈。",
                                     "Create new layers to reuse artwork or provide separate sprites with matching variants."));
    }
    ImGui::Separator();
    for (const auto& layer : s.plan.at("requirements")) {
        const auto key=layer.at("id").get<std::string>();
        const auto selected=s.mapping.value(key,"");
        const auto count=layer.at("variants").get<unsigned>();
        ImGui::PushID(key.c_str());
        ImGui::Text(tr("%s    至少 %u 張差分","%s    %u variants required"),key.c_str(),count);
        ImGui::SetNextItemWidth(-1);
        const bool open=ImGui::BeginCombo("##map",selected.empty() ? tr("選擇目標圖層","Select sprite") : selected.c_str());
        observe("map."+key);
        if (open) {
            if (ImGui::Selectable(tr("清空選擇","None"),selected.empty())) s.mapping.erase(key);
            for (const auto& slot : s.plan.at("available")) {
                const auto id=slot.at("id").get<std::string>();
                const auto capacity=slot.at("variants").get<unsigned>();
                const bool used=selected!=id && std::find(s.mapping.begin(),s.mapping.end(),id)!=s.mapping.end();
                ImGui::BeginDisabled(used || count>capacity);
                const auto label=id+"    "+std::to_string(capacity)+tr(" 張差分    "," variants    ")+
                                 slot.at("image").get<std::string>();
                if (ImGui::Selectable(label.c_str(),selected==id)) s.mapping[key]=id;
                observe("map."+key+"."+id);
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
}

template<class Observe>
void drawAction(Draft& s,const Json& cast,float dpi,Observe observe) {
    const auto& actor=cast.at(s.actor);
    const auto theme=ui::ThemeTokens::dark();
    const auto* here=s.placed(s.actor);
    ImGui::TextColored(theme.accent,"%s    /    %s",actor.at("name").get_ref<const std::string&>().c_str(),s.actor.c_str());
    ImGui::TextDisabled(tr("%zu 層立繪    %zu 種表情","%zu layers    %zu expressions"),
                        actor.at("layers").size(),actor.at("expressions").size());
    const auto tab=[&](Mode mode,const char* label,const char* key) {
        if (ui::button(label,{Kind::Toolbar,s.mode==mode})) { s.mode=mode; s.message.clear(); }
        observe(key);
    };
    if (here) tab(Mode::Expression,tr("表情","Expression"),"edit");
    else tab(Mode::Place,tr("加入本句","Place"),"add");
    if (here || !s.placements.empty()) {
        ImGui::SameLine();
        if (here) tab(Mode::Remove,tr("移出本句","Remove"),"remove");
        else tab(Mode::Replace,tr("替換角色","Replace"),"replace");
    }
    ImGui::SameLine();
    tab(Mode::Copy,tr("複製角色","Copy actor"),"copy");
    ImGui::Separator();
    ImGui::Spacing();
    if (s.mode==Mode::Copy) drawMapping(s,observe);
    else if (s.mode==Mode::Replace) {
        ImGui::TextWrapped("%s",tr("選擇本句原有角色。站位、說話人和角色關鍵幀將隨之轉移。",
                                     "Choose who to replace. Transfer poses, speaker and animation keys."));
        ImGui::SetNextItemWidth(std::min(280*dpi,ImGui::GetContentRegionAvail().x*.7F));
        const bool open=ImGui::BeginCombo(tr("原角色","From"),s.from.c_str());
        observe("from");
        if (open) {
            for (const auto& row : s.placements) {
                const auto id=row.at("actor").get<std::string>();
                if (ImGui::Selectable(id.c_str(),s.from==id)) s.from=id;
                observe("from."+id);
            }
            ImGui::EndCombo();
        }
    } else if (s.mode==Mode::Remove) {
        ImGui::TextWrapped("%s",tr("僅移出本句立繪，保留角色資料和畫外發言。移出前需先處理該角色的動畫。",
                                     "Keep the actor and any off-screen speech. Move animation keys before removing."));
    } else {
        const float width=std::min(290*dpi,ImGui::GetContentRegionAvail().x*.6F);
        ImGui::SetNextItemWidth(width);
        const bool open=ImGui::BeginCombo(tr("初始表情###cast-initial","Initial Expression###cast-initial"),s.expression.c_str());
        observe("face");
        if (open) {
            for (const auto& item : actor.at("expressions").items()) {
                if (ImGui::Selectable(item.key().c_str(),s.expression==item.key())) s.expression=item.key();
                observe("face."+item.key());
            }
            ImGui::EndCombo();
        }
        if (!here) {
            ImGui::SetNextItemWidth(width);
            ImGui::InputFloat(tr("水平偏移","Offset X"),&s.x,0,0,"%.1f");
            observe("x");
            ImGui::SetNextItemWidth(width);
            ImGui::InputFloat(tr("垂直偏移","Offset Y"),&s.y,0,0,"%.1f");
            observe("y");
            ImGui::TextDisabled("%s",tr("使用場景像素。向右和向下為正。","Scene pixels. Right and down are positive."));
        } else {
            ImGui::TextWrapped("%s",tr("設定本句開始時的表情。後續變化可在時間軸編輯。","Set the initial expression. Use the timeline for changes."));
        }
        ImGui::Separator();
        for (const auto& [layer,index] : actor.at("expressions").at(s.expression).items())
            ImGui::Text("%s    /    %s",layer.c_str(),index.dump().c_str());
    }
}

const char* warning(const Draft& s,const Json& cast) {
    if (s.mode==Mode::Copy) {
        if (!s.plan.is_object() || !s.plan.value(s.fresh ? "canInstance" : "canCopy",false))
            return tr("請核對場景圖層和角色數量。","Check sprite and cast capacity.");
        if (s.id.empty() || s.id.size()>64 || s.id.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos || cast.contains(s.id))
            return tr("請輸入未占用的識別碼，可用 1 至 64 個字母、數字、下劃線或連字符。",
                      "Choose an unused ID of 1 to 64 ASCII letters, digits, underscores or hyphens.");
        if (s.name.empty() || s.name.size()>256) return tr("請輸入姓名，最多 256 字節。","Enter a name of up to 256 bytes.");
        if (s.fresh && !tintValue(s.tint)) return tr("請輸入 #RRGGBB 色值或留空。","Use #RRGGBB or leave the tint empty.");
        if (!s.fresh && s.mapping.size()!=s.plan.at("requirements").size()) return tr("請為每層選擇獨立精靈。","Map each layer to a unique sprite.");
    }
    if (s.mode==Mode::Expression && s.placed(s.actor)->at("expression")==s.expression)
        return tr("請選擇另一種表情。","Choose a different expression.");
    return nullptr;
}
} // namespace

void story::drawCast(const NodeEdit& ctx,std::shared_ptr<CastDraft>& dialog,LayeredLineInspector& layers,
                     const Json& document,const Json& node,bool idle) {
    if (!document.contains("cast") || document.at("cast").empty()) return;
    const auto& cast=document.at("cast");
    const auto observe=[&](const std::string& key){ ctx.ui.observe("story.cast."+key); };
    const auto* label=tr("角色與立繪","Cast");
    const auto* title=tr("角色與立繪###StoryCast","Cast and staging###StoryCast");
    ui::nextToolbarItem(ui::buttonWidth(label));
    if (ui::button(label,{Kind::Default,false,!idle})) {
        dialog=std::make_shared<Draft>();
        auto& s=*dialog;
        s.node=ctx.id;
        s.generation=ctx.revision;
        s.placements=node.value("actors",Json::array());
        s.select(cast.contains(layers.castId) ? layers.castId : cast.begin().key(),cast,ctx.session);
        ImGui::OpenPopup(title);
    }
    observe("open");
    if (!dialog || !ImGui::IsPopupOpen(title)) return;
    auto& s=*dialog;
    const auto size=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(952*ctx.ui.dpi,size.x*.92F),std::min(596*ctx.ui.dpi,size.y*.90F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({size.x*.5F,size.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return;
    if (s.generation!=ctx.revision || s.node!=ctx.id) {
        ImGui::TextWrapped("%s",tr("劇本已更新，請關閉後重開。","Story changed. Reopen this window."));
    } else {
        const auto theme=ui::ThemeTokens::dark();
        ImGui::TextColored(theme.accent,tr("本句    %s       出場 %zu 人       角色庫 %zu / 128",
                                          "Line    %s       On stage %zu       Cast %zu / 128"),
                           s.node.c_str(),s.placements.size(),cast.size());
        ImGui::Separator();
        const auto room=ImGui::GetContentRegionAvail();
        const auto h=std::max(115*ctx.ui.dpi,room.y-82*ctx.ui.dpi);
        ImGui::BeginChild("roster",{room.x*.30F,h});
        drawRoster(s,cast,ctx.session,ctx.ui.dpi,observe);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("staging",{0,h},ImGuiChildFlags_Borders);
        ImGui::PushID(s.actor.c_str());
        drawAction(s,cast,ctx.ui.dpi,observe);
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::Separator();
        const auto* alert=warning(s,cast);
        if (!s.message.empty()) ImGui::TextColored(theme.error,"%s",s.message.c_str());
        else if (alert) ImGui::TextColored(theme.warning,"%s",alert);
        else if (s.mode!=Mode::Expression)
            ImGui::TextDisabled("%s",tr("修改角色或站位會更新修訂號。舊版本的存檔將無法讀取。",
                                        "Cast and staging edits update the revision and invalidate older saves."));
        else ImGui::TextDisabled("%s",tr("表情僅套用於目前角色。","Apply only to this actor."));
        const auto* confirm=s.mode==Mode::Copy ? tr("確認複製","Create copy") :
                            s.mode==Mode::Place ? tr("確認上場","Add actor") :
                            s.mode==Mode::Remove ? tr("確認移出","Remove actor") :
                            s.mode==Mode::Replace ? tr("確認替換","Replace actor") : tr("應用表情","Apply expression");
        if (ui::button(confirm,{s.mode==Mode::Remove ? Kind::Danger : Kind::Primary,false,!idle || alert}) &&
            s.submit(cast,ctx.session)) {
            layers.castId=s.mode==Mode::Copy ? s.id : s.actor;
            if (s.mode!=Mode::Copy && s.mode!=Mode::Remove) layers.actor=s.actor;
            ctx.revision=0;
            ctx.error.clear();
            ImGui::CloseCurrentPopup();
        }
        observe("apply");
        ImGui::SameLine();
    }
    if (ui::button(tr("取消","Cancel")) || (ImGui::IsKeyPressed(ImGuiKey_Escape) &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput))
        ImGui::CloseCurrentPopup();
    observe("cancel");
    ImGui::EndPopup();
}
} // namespace azurerender
#endif
