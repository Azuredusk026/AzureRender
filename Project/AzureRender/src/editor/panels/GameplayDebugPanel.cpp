#include "ui/localization/Localization.hpp"
#include "runtime/GameRuntime.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/scripts/ScriptWatchView.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "reflection/Registry.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
namespace azurerender {
#ifndef IMGUI_HAS_DOCK
namespace {
void setFallbackPanelRect(float x,float y,float width,float height) {
    const auto display=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x*x,display.y*y},ImGuiCond_Always);
    ImGui::SetNextWindowSize({display.x*width,display.y*height},ImGuiCond_Always);
}
}
#endif
namespace {
const char* changeLabel(editor_watch::Change state) {
    using editor_watch::Change;
    switch (state) {
    case Change::Added: return ui::tr("新字段");
    case Change::Changed: return ui::tr("值已变化");
    case Change::Removed: return ui::tr("字段已移除");
    case Change::Unavailable: return ui::tr("数据不完整");
    default: return "";
    }
}

void watchCell(const std::string& value, const char* detail = nullptr) {
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(value.c_str());
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 38);
        ImGui::TextUnformatted(value.c_str());
        if (detail && *detail) ImGui::TextDisabled("%s", detail);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void watchValue(const ScriptWatchValue* value) {
    if (!value) return watchCell("-");
    if (const auto* number = std::get_if<double>(value)) {
        char text[48]{};
        std::snprintf(text, sizeof text, "%.8g", *number);
        return watchCell(text, editor_watch::jsonValue(value).dump().c_str());
    }
    watchCell(editor_watch::jsonValue(value).dump(), editor_watch::typeName(value));
}

template<class Observe>
void drawScriptWatch(EditorSession& session, Observe observe) {
    using namespace editor_watch;
    ui::ScopedId scope("script-watch");
    if (!session.playing()) {
        ImGui::TextDisabled("%s", ui::tr("开始试玩以观察脚本变量。"));
        return;
    }
    const editor_watch::View view(session.scripts());
    if (!view.current.enabled) {
        ImGui::TextWrapped("%s", ui::tr("此脚本后端未提供变量观察。"));
        return;
    }
    const bool paused = session.runtime()->state() == RuntimeLifecycle::State::Paused;
    const bool canPin = !view.current.truncated && !view.current.fields.empty();
    const auto action = [&](const char* title, const char* widget, bool enabled = true) {
        const auto* label = ui::tr(title);
        ui::nextToolbarItem(ui::buttonWidth(label));
        const bool pressed = ui::button(label, {ui::ButtonVariant::Default, false, !enabled});
        ui::disabledHint(!enabled, ui::tr(std::string_view(widget) == "watch.step" ?
            "请先暂停预览。" : "请先获取完整的监视数据。"));
        observe(widget);
        return pressed;
    };
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s  %zu", ui::tr("脚本变量"), view.current.fields.size());
    if (action(paused ? "继续" : "暂停", paused ? "watch.resume" : "watch.pause") &&
        !session.execute(paused ? EditorCommand::Resume : EditorCommand::Pause))
        ui::statusText(session.lastError().c_str(), ui::StatusKind::Error);
    if (action("单步", "watch.step", paused) && !session.execute(EditorCommand::Step))
        ui::statusText(session.lastError().c_str(), ui::StatusKind::Error);
    if (action(view.reference ? "更新参考值" : "固定参考值", "watch.pin", canPin)) {
        if (!session.edit("script.watch.pin")) ui::statusText(session.lastError().c_str(), ui::StatusKind::Error);
        return;
    }
    bool differences = false;
    const auto filter = ImGui::GetID("changes");
    if (view.reference) {
        if (action("清除参考值", "watch.clear")) {
            if (!session.edit("script.watch.clear")) ui::statusText(session.lastError().c_str(), ui::StatusKind::Error);
            return;
        }
        differences = ImGui::GetStateStorage()->GetBool(filter);
        const auto* label = ui::tr("只看变化");
        ui::nextToolbarItem(ImGui::GetFrameHeightWithSpacing() + ImGui::CalcTextSize(label).x);
        if (ImGui::Checkbox(label, &differences)) ImGui::GetStateStorage()->SetBool(filter, differences);
        observe("watch.changes");
    } else ImGui::GetStateStorage()->SetBool(filter, false);

    if (view.current.truncated) ui::statusText(ui::tr("已达到观察上限。请减少公开字段。"), ui::StatusKind::Warning);
    if (view.current.skipped) ImGui::TextDisabled("%s  %zu", ui::tr("忽略了不支持的字段"), view.current.skipped);
    if (view.current.fields.empty() && !view.reference) {
        ImGui::TextWrapped("%s", ui::tr("暂无公开字段。脚本可将变量写入 editor_watch。"));
        return;
    }
    const bool compact = ImGui::GetContentRegionAvail().x < 44 * ImGui::GetFontSize();
    const int count = (compact ? 2 : 4) + (view.reference ? 2 : 0);
    const auto flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                       ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    const float height = ImGui::GetTextLineHeightWithSpacing() * 9;
    bool empty = true;
    if (ImGui::BeginTable(view.reference ? "compare" : "fields", count, flags, {0,height})) {
        ImGui::TableSetupScrollFreeze(0,1);
        if (!compact) ImGui::TableSetupColumn(ui::tr("节点"), ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn(ui::tr("名称"), ImGuiTableColumnFlags_WidthStretch, 1.8f);
        if (!compact) ImGui::TableSetupColumn(ui::tr("类型"), ImGuiTableColumnFlags_WidthStretch, .85f);
        if (view.reference) ImGui::TableSetupColumn(ui::tr("参考值"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
        ImGui::TableSetupColumn(ui::tr("当前值"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
        if (view.reference) ImGui::TableSetupColumn(ui::tr("状态"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableHeadersRow();
        view.visit([&](const ScriptWatchKey& key, const ScriptWatchValue* now,
                       const ScriptWatchValue* before, Change change) {
            const bool changed = change != Change::Equal && change != Change::Current;
            if (differences && !changed) return;
            empty = false;
            ImGui::TableNextRow();
            if (!compact) watchCell(key.node, key.asset.c_str());
            const auto segment = [](const std::string& name) {
                return name.find_first_of(".[]") == std::string::npos ? name : "[" + nlohmann::json(name).dump() + "]";
            };
            const auto path = key.group.empty() ? segment(key.name) : segment(key.group) + "." + segment(key.name);
            watchCell(compact ? key.node + " / " + path : path, key.asset.c_str());
            if (!compact) watchCell(typeName(now ? now : before), typeName(before));
            if (view.reference) watchValue(before);
            if (changed) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_PlotHistogram));
            watchValue(now);
            if (view.reference) watchCell(changeLabel(change));
            if (changed) ImGui::PopStyleColor();
        });
        ImGui::EndTable();
    }
    if (empty && differences) ImGui::TextDisabled("%s", ui::tr("当前值与参考值一致。"));
}
} // namespace
void ImGuiEditorLayer::drawGameplayDebugPanel(PanelContext& panelContext){
    const auto& view=panelContext.view();
    ImGui::SetNextWindowSize({370,280},ImGuiCond_FirstUseEver);
    if(!ImGui::Begin(ui::tr("运行诊断###gameplay-debug"),workspace_.open("gameplay-debug"))){ImGui::End();return;}
    if (session_->scripts() || !session_->playing()) {
        drawScriptWatch(*session_, [this](const char* id) { observeWidget(id); });
        ImGui::Separator();
    }
    // Only inspection controls are active in play mode. Preserve the lock
    // on commands which select or edit the authored scene.
    ImGui::BeginDisabled(session_->playing());
    auto overlay=session_->debugOverlay;
    if(ImGui::Checkbox(ui::tr("Collision and camera overlay"),&overlay))session_->edit("viewport.debug-overlay",{{"enabled",overlay}});
    const auto scene=session_->viewScene();auto* runtime=session_->runtime();auto* game=session_->game();
    for(std::size_t index=0;index<scene.nodes.size();++index){const auto& node=scene.nodes[index];
        const auto entity=runtime?runtime->entity(node.id):ecs::kInvalidEntity;
        const bool character=runtime?runtime->world().has<game::Character>(entity):!view.componentData(node.id,"azure.character").is_null();
        const bool body=runtime?runtime->world().has<game::RigidBody>(entity):!view.componentData(node.id,"azure.rigid-body").is_null();
        if(!character&&!body)continue;
        ImGui::PushID(node.id.c_str());
        if(ImGui::Selectable(node.name.empty() ? ui::tr("未命名对象") : node.name.c_str(),view.selectedNode() && view.selectedNode()->id==node.id)){
            for(std::size_t edit=0;edit<view.scene().nodes.size();++edit)if(view.scene().nodes[edit].id==node.id){session_->edit("node.select",{{"index",edit}});break;}
        }
        if(character && game){const auto v=game->physics().velocity(entity);ImGui::Text(ui::tr("Velocity %.2f %.2f %.2f, grounded %s"),v[0],v[1],v[2],game->physics().grounded(entity)?ui::tr("yes"):ui::tr("no"));}
        ImGui::PopID();
    }
    if(game && game->hasCamera()){
        const auto& camera=game->camera();ImGui::Text(ui::tr("Camera distance %.2f / %.2f"),camera.actualDistance(),camera.distance());
        const auto target=camera.target();ImGui::Text(ui::tr("Camera target %.2f %.2f %.2f"),target[0],target[1],target[2]);
    }
    if(game && game->interactionTarget()){
        const auto& target=*game->interactionTarget();ImGui::Text(ui::tr("Interaction: %s"),target.node.c_str());
        if(ui::button(ui::tr("Locate interaction")))for(std::size_t i=0;i<view.scene().nodes.size();++i)if(view.scene().nodes[i].id==target.node){session_->edit("node.select",{{"index",i}});break;}
    }
    if(auto* scripts=session_->scripts())for(const auto& error:scripts->errors()){
        ImGui::TextWrapped("%s",error.c_str());
        for(std::size_t i=0;i<view.scene().nodes.size();++i){const auto& node=view.scene().nodes[i];const auto script=view.componentData(node.id,"azure.script");
            if(!script.is_null() && error.find(script.at("asset").get<std::string>())!=std::string::npos){ImGui::PushID(node.id.c_str());if(ImGui::SmallButton((std::string(ui::tr("定位")) + " " + node.name).c_str()))session_->edit("node.select",{{"index",i}});ImGui::PopID();}}
    }
    ImGui::EndDisabled();
    ImGui::End();
}


}
#endif
