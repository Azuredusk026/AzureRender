#pragma once
#include "EditorActions.hpp"
#include "ui/Icons.hpp"
#include "ui/UiScopes.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace azurerender::studio {
using Mode = EditorContext::GizmoMode;
struct TransformTool {
    Mode mode;
    ui::Icon icon;
    const char* id;
    const char* label;
    const char* binding;
};
inline constexpr TransformTool transforms[] = {
    {Mode::Select,    ui::Icon::Select, "mode.Hand",   "选择", "editor.shortcuts.select"},
    {Mode::Translate, ui::Icon::Move,   "mode.Move",   "移动", "editor.shortcuts.move"},
    {Mode::Rotate,    ui::Icon::Rotate, "mode.Rotate", "旋转", "editor.shortcuts.rotate"},
    {Mode::Scale,     ui::Icon::Scale,  "mode.Scale",  "缩放", "editor.shortcuts.scale"}
};

inline void transformOptions(EditorSession& session, const EditorChrome::Observer& observe) {
    const bool world = session.context().gizmoSpace() == EditorContext::GizmoSpace::World;
    const bool active = session.context().gizmoPivot() == EditorContext::GizmoPivot::Active;
    const auto option = [&](const char* label, const char* key, const char* value, bool selected) {
        if (ImGui::MenuItem(ui::tr(label), nullptr, selected)) session.edit("viewport.gizmo-options", {{key, value}});
        observe(std::string("gizmo.") + key + "." + value);
    };
    option("世界坐标", "space", "world", world);
    option("局部坐标", "space", "local", !world);
    ImGui::Separator();
    option("活动对象原点", "pivot", "active", active);
    option("选区包围盒中心", "pivot", "bounds", !active);
    ImGui::Separator();
    for (const auto& [label, setting] : std::array<std::pair<const char*, const char*>, 3>{{
        {"Move step", "editor.gizmo.moveStep"}, {"Rotate degrees", "editor.gizmo.rotateStep"},
        {"Scale step", "editor.gizmo.scaleStep"}}}) {
        float step = session.settings().get(setting).get<float>();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
        if (ImGui::InputFloat(ui::tr(label), &step, 0, 0, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue))
            session.edit("settings.set", {{"name", setting}, {"value", step}, {"source", "user-file"}});
        observe(setting);
    }
}

inline void drawToolbar(EditorSession& session, EditorActions* actions, EditorNotifications* notifications,
                        bool sampling, float dpi, const EditorChrome::Observer& observe) {
    const auto colors = ui::ThemeTokens::dark();
    const auto width = ImGui::GetWindowWidth();
    const auto unit = std::min(34.F * dpi, width / 9.F);
    const float height = std::min(29.F * dpi, unit);
    const float gap = 2.F * dpi;
    const float padding = 9.F * dpi;
    const float top = std::floor((ImGui::GetWindowHeight() - height) * .5F);
    const float middle = std::floor((width - (3.62F * unit + 3 * gap)) * .5F);
    const auto iconButton = [&](float x, float w, const char* id, ui::Icon symbol, const std::string& hint,
                                bool selected, const char* reason, ImVec4 tint, const char* text = nullptr) {
        ImGui::SetCursorPos({x, top});
        ImGui::PushID(id);
        ImGui::BeginDisabled(reason != nullptr);
        ImGui::PushStyleColor(ImGuiCol_Button, selected ? colors.selected : colors.control);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, selected ? colors.selectedHover : colors.hover);
        const bool clicked = ImGui::Button("##icon", {w, height});
        ImGui::PopStyleColor(2);
        observe(id);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", reason ? reason : hint.c_str());
        const auto p = ImGui::GetItemRectMin();
        const float size = std::min(16.F * dpi, std::min(height, w) * .76F);
        const float space = text ? ImGui::CalcTextSize(text).x + 6.F * dpi : 0.F;
        const auto left = p.x + (w - size - space) * .5F;
        ui::drawIcon(symbol, {left, p.y + (height - size) * .5F}, size, ImGui::GetColorU32(tint));
        if (text) ImGui::GetWindowDrawList()->AddText({left + size + 6.F*dpi, p.y + (height - ImGui::GetFontSize()) * .5F},
                                                      ImGui::GetColorU32(tint), text);
        ImGui::EndDisabled();
        ImGui::PopID();
        return clicked;
    };

    const auto* lock = session.playing() || session.building() ? ui::tr("请先停止预览或等待发布结束。") :
        session.gizmo().active() ? ui::tr("请先结束当前变换。") : sampling ? ui::tr("请先结束采样。") : nullptr;
    const bool world = session.context().gizmoSpace() == EditorContext::GizmoSpace::World;
    const bool snap = session.settings().get("editor.gizmo.snap").get<bool>();
    const auto setMode = [&](Mode mode) {
        if (session.edit("viewport.gizmo-mode", {{"value", static_cast<unsigned>(mode)}}) && actions)
            actions->focusPanel("viewport");
    };
    const auto toggleSnap = [&] {
        session.edit("settings.set", {{"name", "editor.gizmo.snap"}, {"value", !snap}, {"source", "user-file"}});
    };
    const bool collapse = padding + 6 * (unit + gap) + 12.F*dpi > middle;
    if (collapse) {
        if (iconButton(padding, unit, "toolbar.transforms", ui::Icon::Move, ui::tr("变换工具"), false, lock, colors.text))
            ImGui::OpenPopup("transforms");
        if (ImGui::BeginPopup("transforms")) {
            for (const auto& tool : transforms) {
                const auto key = session.settings().get(tool.binding).get<std::string>();
                if (ImGui::MenuItem(ui::tr(tool.label), key.c_str(), session.context().gizmoMode() == tool.mode))
                    setMode(tool.mode);
                observe(tool.id);
            }
            if (ImGui::BeginMenu(ui::tr("变换选项"))) {
                transformOptions(session, observe);
                ImGui::EndMenu();
            }
            observe("gizmo.options");
            if (ImGui::MenuItem(ui::tr("吸附"), nullptr, snap)) toggleSnap();
            observe("gizmo.snap");
            ImGui::EndPopup();
        }
    } else {
        auto x = padding;
        for (const auto& tool : transforms) {
            const auto hint = std::string(ui::tr(tool.label)) + " (" + session.settings().get(tool.binding).get<std::string>() + ")";
            const bool selected = session.context().gizmoMode() == tool.mode;
            if (iconButton(x, unit, tool.id, tool.icon, hint, selected, lock, selected ? colors.accent : colors.text))
                setMode(tool.mode);
            x += unit + gap;
        }
        x += 8.F * dpi;
        if (iconButton(x, unit, "gizmo.options", world ? ui::Icon::Globe : ui::Icon::Local,
                ui::tr(world ? "世界坐标 · 变换选项" : "局部坐标 · 变换选项"), !world, lock, colors.text))
            ImGui::OpenPopup("coordinates");
        if (ImGui::BeginPopup("coordinates")) {
            transformOptions(session, observe);
            ImGui::EndPopup();
        }
        if (iconButton(x + unit + gap, unit, "gizmo.snap", ui::Icon::Snap, ui::tr("Snap (Ctrl)"),
                       snap, lock, snap ? colors.accent : colors.text)) toggleSnap();
    }

    const bool running = session.playing();
    const bool paused = EditorChrome::enabled(session, EditorCommand::Resume);
    auto x = middle;
    const auto execute = [&](EditorCommand command) {
        if (notifications) notifications->execute(session, command);
        else static_cast<void>(session.execute(command));
    };
    const auto playButton = [&](const char* id, const char* label, ui::Icon icon, EditorCommand command,
                                bool selected, ImVec4 tint) {
        if (iconButton(x, unit, id, icon, ui::tr(label), selected, EditorChrome::disabledReason(session, command), tint))
            execute(command);
        x += unit + gap;
    };
    if (running) playButton("stop", "停止", ui::Icon::Stop, EditorCommand::Stop, true, colors.error);
    else playButton("play", "运行", ui::Icon::Play, EditorCommand::Play, false, colors.accent);
    const auto* reason = EditorChrome::disabledReason(session, EditorCommand::Simulate);
    if (iconButton(x, unit*.62F, "play.options", ui::Icon::Down, ui::tr("预览模式"), false, reason, colors.muted))
        ImGui::OpenPopup("play-options");
    if (ImGui::BeginPopup("play-options")) {
        if (ImGui::MenuItem(ui::tr("模拟"), nullptr, false, !reason)) execute(EditorCommand::Simulate);
        observe("simulate");
        ui::disabledHint(reason != nullptr, reason);
        ImGui::EndPopup();
    }
    x += unit*.62F + gap;
    if (paused) playButton("resume", "继续", ui::Icon::Play, EditorCommand::Resume, true, colors.accent);
    else playButton("pause", "暂停", ui::Icon::Pause, EditorCommand::Pause, false, colors.text);
    playButton("step", "单步", ui::Icon::Step, EditorCommand::Step, false, colors.text);
    const char* text = width - x > 112.F*dpi ? "Ctrl+K" : nullptr;
    const auto searchWidth = text ? ImGui::CalcTextSize(text).x + 44.F*dpi : unit;
    if (iconButton(width - padding - searchWidth, searchWidth, "menu.commands", ui::Icon::Search,
                   ui::tr("搜索命令、面板、场景对象或资源"), false,
                   actions ? nullptr : ui::tr("当前窗口不支持此操作。"), colors.text, text))
        actions->palette.requestOpen();
}
} // namespace azurerender::studio
