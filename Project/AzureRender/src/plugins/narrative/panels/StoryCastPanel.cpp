#include "StoryWritingTools.hpp"
#include "StoryControls.hpp"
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
using story::PropertyTable;
using story::hint;
using story::label;

template<class Observe>
void drawRoster(Draft& s,const Json& cast,EditorSession& session,float dpi,Observe observe) {
    {
        PropertyTable filter("##roster-filter");
        filter.row(label("Search","搜尋"),[&] {
            ui::inputText("##search",s.search);
            observe("search");
            hint(label("Filter actors by name or ID.","依角色姓名或識別碼篩選。"));
        });
    }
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
        const auto title=cast.at(key).at("name").get<std::string>()+"    "+key;
        const auto* here=s.placed(key);
        const auto detail=here ? label("On stage    ","本句出場    ")+here->at("expression").get<std::string>()
                               : std::string(label("Off stage","本句未出場"));
        if (story::listItem(i,s.actor==key,title,detail,dpi) && s.actor!=key) s.select(key,cast,session);
        observe("row."+key);
        hint(label("Select this actor to edit the staging or make a copy.","選取角色以編輯本句演出或建立副本。"));
    }
    if (visible.empty()) ImGui::TextDisabled("%s",label("No matching actors.","找不到相符的角色。"));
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
    ImGui::TextWrapped("%s",label("New sprites share the original images, normals and variants. Undo restores the scene and cast together.",
                                  "新精靈沿用原有圖片、法線與差分。復原時會一併還原場景與角色。"));
    {
        PropertyTable usage("##usage");
        const auto meter=[&](const char* name,unsigned current,unsigned extra,unsigned limit) {
            usage.row(name,[&] {
                const auto text=std::to_string(current)+" + "+std::to_string(extra)+" / "+std::to_string(limit);
                ImGui::ProgressBar(float(current+extra)/float(limit),{-1,0},text.c_str());
                hint(label("Current use plus the new actor, up to the scene limit.","目前用量加上新角色所需的數量，以及場景上限。"));
            });
        };
        meter(label("Layers","圖層"),plan.at("items"),static_cast<unsigned>(plan.at("requirements").size()),plan.at("itemLimit"));
        meter(label("Image Bindings","圖片綁定"),plan.at("bindings"),plan.at("extraBindings"),plan.at("bindingLimit"));
    }
    if (!plan.at("canInstance").get<bool>()) {
        ui::statusText(label("Check the sprite type and the available layers, bindings and cast slots.",
                             "請確認精靈類型，以及圖層、綁定和角色的可用數量。"),ui::StatusKind::Warning);
        return;
    }
    const char* help=label("Choose a color or enter #RRGGBB. Leave blank to keep the original colors.",
                           "請選擇色彩或輸入 #RRGGBB。留空即可保留原色。");
    PropertyTable tint("##tint");
    tint.row(label("Group Tint","整組色調"),[&] {
        float rgb[]{1.F,1.F,1.F};
        tintValue(s.tint,rgb);
        if (ImGui::ColorEdit3("##picker",rgb,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel)) {
            char hex[8];
            const auto channel=[](float v){return static_cast<unsigned>(std::lround(std::clamp(v,0.F,1.F)*255.F));};
            std::snprintf(hex,sizeof(hex),"#%02x%02x%02x",channel(rgb[0]),channel(rgb[1]),channel(rgb[2]));
            s.tint=hex;
        }
        ImGui::SameLine();
        const auto* clear=label("Reset Tint","還原色調");
        const auto reserve=ui::buttonWidth(clear)+ImGui::GetStyle().ItemSpacing.x;
        const bool together=ImGui::GetContentRegionAvail().x>=reserve+ui::buttonWidth("#RRGGBB");
        ImGui::SetNextItemWidth(together ? -reserve : -1.F);
        ui::inputText("##hex",s.tint);
        observe("tint");
        hint(help);
        if (together) ImGui::SameLine();
        if (ui::button(clear,{Kind::Default,false,s.tint.empty(),s.tint.empty() ?
                label("Each layer already uses its original color.","各圖層已使用原色。") :
                label("Restore the original color of each layer.","還原每個圖層的原色。")})) s.tint.clear();
        observe("clearTint");
    });
}

template<class Observe>
void drawMapping(Draft& s,Observe observe) {
    if (!s.plan.is_object() || !s.plan.contains("requirements")) return;
    {
        PropertyTable copy("##copy-settings");
        copy.row(label("Sprite Layers","精靈圖層"),[&] {
            if (ui::button(label("New Layers","新增圖層"),{Kind::Toolbar,s.fresh,false,
                    label("Create a set of layers for this actor.","為新角色建立一組獨立的圖層。")})) {
                s.fresh=true;
                s.message.clear();
            }
            observe("fresh");
            const auto* existing=label("Existing Layers","現有圖層");
            ui::nextToolbarItem(ui::buttonWidth(existing));
            if (ui::button(existing,{Kind::Toolbar,!s.fresh,false,
                    label("Assign free sprite layers from this scene.","指定場景中尚未使用的精靈圖層。")})) {
                s.fresh=false;
                s.message.clear();
            }
            observe("existing");
        });
        if (s.fresh || s.plan.at("canCopy").get<bool>()) {
            copy.row(label("Actor ID","角色識別碼"),[&] {
                ui::inputText("##id",s.id);
                observe("id");
                hint(label("Choose a unique ID for the new actor.","為新角色指定唯一的識別碼。"));
            });
            copy.row(label("Display Name","顯示名稱"),[&] {
                ui::inputText("##name",s.name);
                observe("copy.name");
                hint(label("Name shown in dialogue.","對話中顯示的角色名稱。"));
            });
        }
    }
    if (s.fresh) { drawNewLayers(s,observe); return; }
    if (s.plan.at("canCopy").get<bool>())
        ImGui::TextWrapped("%s",label("Check the artwork and variant order. Each layer belongs to one actor.",
                                      "請確認圖片和差分順序。每個圖層只能指派給一位角色。"));
    else ui::statusText(label("Not enough free sprite layers or cast slots. Create new layers or add sprites with matching variants.",
                              "可用的圖層或角色名額不足。請新增圖層，或加入差分相符的精靈。"),ui::StatusKind::Warning);
    ImGui::Separator();
    PropertyTable mapping("##map-layers");
    for (const auto& layer : s.plan.at("requirements")) {
        const auto key=layer.at("id").get<std::string>();
        const auto selected=s.mapping.value(key,"");
        const auto count=layer.at("variants").get<unsigned>();
        const auto title=key+"    "+std::to_string(count)+label(" variants"," 張差分");
        mapping.row(title.c_str(),[&] {
            if (ImGui::BeginCombo("##map",selected.empty() ? label("Select Sprite","選擇精靈") : selected.c_str())) {
                if (ImGui::Selectable(label("None","無"),selected.empty())) s.mapping.erase(key);
                hint(label("Clear the layer assignment.","清除圖層指派。"));
                for (const auto& slot : s.plan.at("available")) {
                    const auto id=slot.at("id").get<std::string>();
                    const auto capacity=slot.at("variants").get<unsigned>();
                    const bool used=selected!=id && std::find(s.mapping.begin(),s.mapping.end(),id)!=s.mapping.end();
                    ui::ScopedDisabled disabled(used || count>capacity);
                    const auto text=id+"    "+std::to_string(capacity)+label(" variants    "," 張差分    ")+
                                    slot.at("image").get<std::string>();
                    if (ImGui::Selectable(text.c_str(),selected==id)) s.mapping[key]=id;
                    observe("map."+key+"."+id);
                    hint(used ? label("This sprite is assigned to another layer.","此精靈已指派給其他圖層。") :
                         count>capacity ? label("This sprite has too few variants.","此精靈的差分數量不足。") : text.c_str());
                }
                ImGui::EndCombo();
            }
            observe("map."+key);
            hint(label("Choose a sprite with at least the listed number of variants.","選擇符合所列差分數量的精靈。"));
        });
    }
}

template<class Observe>
void drawAction(Draft& s,const Json& cast,Observe observe) {
    const auto& actor=cast.at(s.actor);
    const auto* here=s.placed(s.actor);
    ImGui::TextColored(ui::ThemeTokens::dark().accent,"%s    /    %s",
                       actor.at("name").get_ref<const std::string&>().c_str(),s.actor.c_str());
    ImGui::TextDisabled(label("%zu layers    %zu expressions","%zu 層立繪    %zu 種表情"),
                        actor.at("layers").size(),actor.at("expressions").size());
    const auto tab=[&](Mode mode,const char* title,const char* key,const char* tip) {
        if (ui::button(title,{Kind::Toolbar,s.mode==mode,false,tip})) { s.mode=mode; s.message.clear(); }
        observe(key);
    };
    if (here) tab(Mode::Expression,label("Expression","表情"),"edit",
                  label("Set the expression at the start of this line.","設定本句開始時的表情。"));
    else tab(Mode::Place,label("Place","加入本句"),"add",
             label("Add the actor to this line and set the starting pose.","將角色加入本句並設定初始姿態。"));
    if (here || !s.placements.empty()) {
        ImGui::SameLine();
        if (here) tab(Mode::Remove,label("Remove","移出本句"),"remove",
                      label("Remove the actor from this line only.","只將角色移出本句。"));
        else tab(Mode::Replace,label("Replace","替換角色"),"replace",
                 label("Replace an actor already on stage.","替換本句已出場的角色。"));
    }
    const auto* copy=label("Copy Actor","複製角色");
    ui::nextToolbarItem(ui::buttonWidth(copy));
    tab(Mode::Copy,copy,"copy",label("Create another actor with this artwork.","使用這位角色的立繪建立新角色。"));
    ImGui::Separator();
    if (s.mode==Mode::Copy) drawMapping(s,observe);
    else if (s.mode==Mode::Replace) {
        ImGui::TextWrapped("%s",label("The new actor inherits the pose, dialogue and animation keys.",
                                      "替換角色時會一併轉移站位、對話與動畫關鍵影格。"));
        PropertyTable replacement("##replacement");
        replacement.row(label("Replace Actor","原角色"),[&] {
            if (ImGui::BeginCombo("##from",s.from.c_str())) {
                for (const auto& row : s.placements) {
                    const auto id=row.at("actor").get<std::string>();
                    if (ImGui::Selectable(id.c_str(),s.from==id)) s.from=id;
                    observe("from."+id);
                    hint(cast.at(id).at("name").get_ref<const std::string&>().c_str());
                }
                ImGui::EndCombo();
            }
            observe("from");
            hint(label("Choose the actor to replace on this line.","選擇要在本句替換的角色。"));
        });
    } else if (s.mode==Mode::Remove) {
        ImGui::TextWrapped("%s",label("The actor stays in the cast and can speak off screen. Move animation keys before removing.",
                                      "保留角色資料與畫外發言。移出前請先調整該角色的動畫關鍵影格。"));
    } else {
        {
            PropertyTable stage("##stage");
            stage.row(label("Initial Expression","初始表情"),[&] {
                if (ImGui::BeginCombo("##cast-initial",s.expression.c_str())) {
                    for (const auto& item : actor.at("expressions").items()) {
                        if (ImGui::Selectable(item.key().c_str(),s.expression==item.key())) s.expression=item.key();
                        observe("face."+item.key());
                        hint(item.key().c_str());
                    }
                    ImGui::EndCombo();
                }
                observe("face");
                hint(label("Set the starting expression. Use the timeline for later changes.",
                           "設定本句開始時的表情，後續變化可在時間軸編輯。"));
            });
            if (!here) {
                stage.row(label("Offset X","水平偏移"),[&] {
                    ImGui::InputFloat("##x",&s.x,0,0,"%.1f px");
                    observe("x");
                    hint(label("Positive values move right in scene pixels.","正值表示向右移動的場景像素數。"));
                });
                stage.row(label("Offset Y","垂直偏移"),[&] {
                    ImGui::InputFloat("##y",&s.y,0,0,"%.1f px");
                    observe("y");
                    hint(label("Positive values move down in scene pixels.","正值表示向下移動的場景像素數。"));
                });
            }
        }
        ImGui::SeparatorText(label("Expression Layers","表情圖層"));
        PropertyTable variants("##variants");
        for (const auto& item : actor.at("expressions").at(s.expression).items()) {
            variants.row(item.key().c_str(),[&] {
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled(label("Variant %s","差分 %s"),item.value().dump().c_str());
            });
        }
    }
}

const char* warning(const Draft& s,const Json& cast) {
    if (s.mode==Mode::Copy) {
        if (!s.plan.is_object() || !s.plan.value(s.fresh ? "canInstance" : "canCopy",false))
            return label("Check the sprite layers and cast capacity.","請確認場景圖層與角色數量。");
        if (s.id.empty() || s.id.size()>64 || s.id.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos || cast.contains(s.id))
            return label("Enter a unique ID of 1 to 64 letters, numbers, underscores or hyphens.",
                         "請輸入未使用的識別碼，限 1 至 64 個英文字母、數字、底線或連字號。");
        if (s.name.empty() || s.name.size()>256) return label("Enter a name of up to 256 bytes.","請輸入姓名，最多 256 位元組。");
        if (s.fresh && !tintValue(s.tint)) return label("Use #RRGGBB or leave the tint blank.","請輸入 #RRGGBB 色值或留空。");
        if (!s.fresh && s.mapping.size()!=s.plan.at("requirements").size())
            return label("Assign a different sprite to each layer.","請為每個圖層指派不同的精靈。");
    }
    if (s.mode==Mode::Expression && s.placed(s.actor)->at("expression")==s.expression)
        return label("Choose a different expression.","請選擇另一種表情。");
    return nullptr;
}
} // namespace

void story::drawCast(const NodeEdit& ctx,std::shared_ptr<CastDraft>& dialog,LayeredLineInspector& layers,
                     const Json& document,const Json& node,bool idle,bool open) {
    if (!document.contains("cast") || document.at("cast").empty()) return;
    const auto& cast=document.at("cast");
    const auto observe=[&](const std::string& key){ ctx.ui.observe("story.cast."+key); };
    const auto* title=label("Cast and Staging###StoryCast","角色與立繪###StoryCast");
    if (open && idle) {
        dialog=std::make_shared<Draft>();
        auto& s=*dialog;
        s.node=ctx.id;
        s.generation=ctx.revision;
        s.placements=node.value("actors",Json::array());
        s.select(cast.contains(layers.castId) ? layers.castId : cast.begin().key(),cast,ctx.session);
        ImGui::OpenPopup(title);
    }
    if (!dialog || !ImGui::IsPopupOpen(title)) return;
    auto& s=*dialog;
    const auto size=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSizeConstraints({std::min(620*ctx.ui.dpi,size.x*.92F),std::min(380*ctx.ui.dpi,size.y*.90F)},size);
    ImGui::SetNextWindowSize({std::min(952*ctx.ui.dpi,size.x*.92F),std::min(596*ctx.ui.dpi,size.y*.90F)},ImGuiCond_Appearing);
    ImGui::SetNextWindowPos({size.x*.5F,size.y*.5F},ImGuiCond_Appearing,{.5F,.5F});
    if (!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_NoSavedSettings)) return;
    if (s.generation!=ctx.revision || s.node!=ctx.id) {
        ImGui::TextWrapped("%s",label("The story changed. Reopen Cast to continue.","故事已更新，請關閉並重新開啟角色面板。"));
    } else {
        const auto theme=ui::ThemeTokens::dark();
        ImGui::TextColored(theme.accent,label("Line    %s       On stage %zu       Cast %zu / 128",
                                              "本句    %s       出場 %zu 人       角色庫 %zu / 128"),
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
        drawAction(s,cast,observe);
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::Separator();
        const auto* alert=warning(s,cast);
        if (!s.message.empty()) ui::statusText(story::message(s.message),ui::StatusKind::Error);
        else if (alert) ui::statusText(alert,ui::StatusKind::Warning);
        else if (s.mode!=Mode::Expression)
            ui::statusText(label("Cast and staging changes invalidate older saves.","修改角色或站位後，舊版存檔將無法載入。"),
                           ui::StatusKind::Neutral);
        else ImGui::TextDisabled("%s",label("Change the expression for this actor only.","只變更目前角色的表情。"));
        const auto* confirm=s.mode==Mode::Copy ? label("Create Copy","建立副本") :
                            s.mode==Mode::Place ? label("Add Actor","加入角色") :
                            s.mode==Mode::Remove ? label("Remove Actor","移出角色") :
                            s.mode==Mode::Replace ? label("Replace Actor","替換角色") : label("Apply Expression","套用表情");
        const auto* tip=!idle ? label("Finish the current edit or preview first.","請先結束目前的編輯或預覽。") :
                        alert ? alert : label("Apply the staging change and close this window.","套用角色或演出變更並關閉視窗。");
        if (ui::button(confirm,{s.mode==Mode::Remove ? Kind::Danger : Kind::Primary,false,!idle || alert,tip}) &&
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
    if (ui::button(label("Cancel","取消"),{Kind::Default,false,false,
            label("Close without changing the cast or staging.","關閉視窗並保留原有角色與演出設定。")}) ||
        (ImGui::IsKeyPressed(ImGuiKey_Escape) &&
        ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput))
        ImGui::CloseCurrentPopup();
    observe("cancel");
    ImGui::EndPopup();
}
} // namespace azurerender
#endif
