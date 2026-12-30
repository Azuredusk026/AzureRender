#include "StoryWritingTools.hpp"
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
    return ui::language()==ui::Language::Chinese ? zh : en;
}

template<class Observe>
void drawRoster(Draft& s,const Json& cast,EditorSession& session,float dpi,Observe observe) {
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.72F);
    ui::inputText(tr("查找角色","Find"),s.search);
    observe("search");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",tr("按姓名或标识筛选","Filter by name or ID"));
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
        const auto detail=here ? tr("本句出场    ","On stage    ")+here->at("expression").get<std::string>()
                               : std::string(tr("本句未出场","Off stage"));
        if (story::listItem(i,s.actor==key,label,detail,dpi) && s.actor!=key) s.select(key,cast,session);
        observe("row."+key);
    }
    if (visible.empty()) ImGui::TextDisabled("%s",tr("没有匹配的角色","No matches"));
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
    ImGui::TextWrapped("%s",tr("复制精灵并沿用图片、法线和差分。场景与角色库一起保存，可一步撤销。",
                                 "Copy sprites using the same images, normals and variants. Undo scene and cast together."));
    meter(plan.at("items"),static_cast<unsigned>(plan.at("requirements").size()),plan.at("itemLimit"),tr("图层","Layers"));
    meter(plan.at("bindings"),plan.at("extraBindings"),plan.at("bindingLimit"),tr("图像绑定","Image bindings"));
    if (!plan.at("canInstance").get<bool>()) {
        ImGui::TextColored(theme.warning,"%s",tr("仅支持精灵组，请核对图层、绑定和角色容量。",
                                                "Check sprite type and available layer, binding and cast capacity."));
        return;
    }
    ImGui::Separator();
    ImGui::TextUnformatted(tr("整组色调（可选）","Group tint (optional)"));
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
    ImGui::TextDisabled("%s",tr("点击色块或输入 #RRGGBB。留空沿用每层原色。",
                                  "Pick a color or enter #RRGGBB. Leave empty to keep per-layer tints."));
}

template<class Observe>
void drawMapping(Draft& s,Observe observe) {
    const auto theme=ui::ThemeTokens::dark();
    if (!s.plan.is_object() || !s.plan.contains("requirements")) return;
    if (ui::button(tr("新建独立图层","New layers"),{Kind::Toolbar,s.fresh})) { s.fresh=true; s.message.clear(); }
    observe("fresh");
    ImGui::SameLine();
    if (ui::button(tr("分配已有图层","Map existing"),{Kind::Toolbar,!s.fresh})) { s.fresh=false; s.message.clear(); }
    observe("existing");
    const bool fits=s.fresh || s.plan.at("canCopy").get<bool>();
    if (fits) {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.36F);
        ui::inputText(tr("新标识","New ID"),s.id);
        observe("id");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*.7F);
        ui::inputText(tr("姓名","Name"),s.name);
        observe("copy.name");
        if (s.fresh) { drawNewLayers(s,observe); return; }
        ImGui::TextWrapped("%s",tr("核对图片和差分顺序。所选图层将由新角色独占。",
                                     "Check artwork and variant order. The new actor will own these layers."));
    } else {
        ImGui::TextColored(theme.warning,"%s",tr("当前场景没有足够的独立图层或角色名额。",
                                                  "Insufficient free sprite layers or cast capacity."));
        ImGui::TextWrapped("%s",tr("使用「新建独立图层」复用图片，或准备另一组有对应差分的精灵。",
                                     "Create new layers to reuse artwork or provide separate sprites with matching variants."));
    }
    ImGui::Separator();
    for (const auto& layer : s.plan.at("requirements")) {
        const auto key=layer.at("id").get<std::string>();
        const auto selected=s.mapping.value(key,"");
        const auto count=layer.at("variants").get<unsigned>();
        ImGui::PushID(key.c_str());
        ImGui::Text(tr("%s    至少 %u 张差分","%s    %u variants required"),key.c_str(),count);
        ImGui::SetNextItemWidth(-1);
        const bool open=ImGui::BeginCombo("##map",selected.empty() ? tr("选择目标图层","Select sprite") : selected.c_str());
        observe("map."+key);
        if (open) {
            if (ImGui::Selectable(tr("清空选择","None"),selected.empty())) s.mapping.erase(key);
            for (const auto& slot : s.plan.at("available")) {
                const auto id=slot.at("id").get<std::string>();
                const auto capacity=slot.at("variants").get<unsigned>();
                const bool used=selected!=id && std::find(s.mapping.begin(),s.mapping.end(),id)!=s.mapping.end();
                ImGui::BeginDisabled(used || count>capacity);
                const auto label=id+"    "+std::to_string(capacity)+tr(" 张差分    "," variants    ")+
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
    ImGui::TextDisabled(tr("%zu 层立绘    %zu 种表情","%zu layers    %zu expressions"),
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
        else tab(Mode::Replace,tr("替换角色","Replace"),"replace");
    }
    ImGui::SameLine();
    tab(Mode::Copy,tr("复制角色","Copy actor"),"copy");
    ImGui::Separator();
    ImGui::Spacing();
    if (s.mode==Mode::Copy) drawMapping(s,observe);
    else if (s.mode==Mode::Replace) {
        ImGui::TextWrapped("%s",tr("选择本句原有角色。站位、说话人和角色关键帧将随之转移。",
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
        ImGui::TextWrapped("%s",tr("仅移出本句立绘，保留角色资料和画外发言。移出前需先处理该角色的动画。",
                                     "Keep the actor and any off-screen speech. Move animation keys before removing."));
    } else {
        const float width=std::min(290*dpi,ImGui::GetContentRegionAvail().x*.6F);
        ImGui::SetNextItemWidth(width);
        const bool open=ImGui::BeginCombo(tr("初始表情","Expression"),s.expression.c_str());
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
            ImGui::TextDisabled("%s",tr("使用场景像素。向右和向下为正。","Scene pixels. Right and down are positive."));
        } else {
            ImGui::TextWrapped("%s",tr("设置本句开始时的表情。后续变化可在时间轴编辑。","Set the initial expression. Use the timeline for changes."));
        }
        ImGui::Separator();
        for (const auto& [layer,index] : actor.at("expressions").at(s.expression).items())
            ImGui::Text("%s    /    %s",layer.c_str(),index.dump().c_str());
    }
}

const char* warning(const Draft& s,const Json& cast) {
    if (s.mode==Mode::Copy) {
        if (!s.plan.is_object() || !s.plan.value(s.fresh ? "canInstance" : "canCopy",false))
            return tr("请核对场景图层和角色数量。","Check sprite and cast capacity.");
        if (s.id.empty() || s.id.size()>64 || s.id.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos || cast.contains(s.id))
            return tr("请输入未占用的标识，可用 1 至 64 个字母、数字、下划线或连字符。",
                      "Choose an unused ID of 1 to 64 ASCII letters, digits, underscores or hyphens.");
        if (s.name.empty() || s.name.size()>256) return tr("请输入姓名，最多 256 字节。","Enter a name of up to 256 bytes.");
        if (s.fresh && !tintValue(s.tint)) return tr("请输入 #RRGGBB 色值或留空。","Use #RRGGBB or leave the tint empty.");
        if (!s.fresh && s.mapping.size()!=s.plan.at("requirements").size()) return tr("请为每层选择独立精灵。","Map each layer to a unique sprite.");
    }
    if (s.mode==Mode::Expression && s.placed(s.actor)->at("expression")==s.expression)
        return tr("请选择另一种表情。","Choose a different expression.");
    return nullptr;
}
} // namespace

void story::drawCast(const NodeEdit& ctx,std::shared_ptr<CastDraft>& dialog,LayeredLineInspector& layers,
                     const Json& document,const Json& node,bool idle) {
    if (!document.contains("cast") || document.at("cast").empty()) return;
    const auto& cast=document.at("cast");
    const auto observe=[&](const std::string& key){ ctx.ui.observe("story.cast."+key); };
    const auto* label=tr("角色与立绘","Cast");
    const auto* title=tr("角色与立绘###StoryCast","Cast and staging###StoryCast");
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
        ImGui::TextWrapped("%s",tr("剧本已更新，请关闭后重开。","Story changed. Reopen this window."));
    } else {
        const auto theme=ui::ThemeTokens::dark();
        ImGui::TextColored(theme.accent,tr("本句    %s       出场 %zu 人       角色库 %zu / 128",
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
            ImGui::TextDisabled("%s",tr("修改角色或站位会更新修订号。旧版本的存档将无法读取。",
                                        "Cast and staging edits update the revision and invalidate older saves."));
        else ImGui::TextDisabled("%s",tr("表情仅应用于当前角色。","Apply only to this actor."));
        const auto* confirm=s.mode==Mode::Copy ? tr("确认复制","Create copy") :
                            s.mode==Mode::Place ? tr("确认上场","Add actor") :
                            s.mode==Mode::Remove ? tr("确认移出","Remove actor") :
                            s.mode==Mode::Replace ? tr("确认替换","Replace actor") : tr("应用表情","Apply expression");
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
