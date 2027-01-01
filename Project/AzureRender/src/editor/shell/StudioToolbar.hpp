#pragma once
#include "EditorActions.hpp"
#include "LayoutMenu.hpp"
#include "runtime/GameRuntime.hpp"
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
    {Mode::Select,    ui::Icon::Select, "mode.Hand",   "View Tool", "editor.shortcuts.select"},
    {Mode::Translate, ui::Icon::Move,   "mode.Move",   "移动", "editor.shortcuts.move"},
    {Mode::Rotate,    ui::Icon::Rotate, "mode.Rotate", "旋转", "editor.shortcuts.rotate"},
    {Mode::Scale,     ui::Icon::Scale,  "mode.Scale",  "缩放", "editor.shortcuts.scale"}
};

// The View tool uses the existing Select mode so saved shortcuts and mode IDs stay stable.
inline void drawHand(ImVec2 origin, float size, ImU32 color) {
    auto& draw = *ImGui::GetWindowDrawList();
    const auto point = [&](float x, float y) { return ImVec2{origin.x + x*size, origin.y + y*size}; };
    draw.AddRectFilled(point(.26F,.43F), point(.92F,.97F), color, size*.23F);
    constexpr float fingertips[] = {.16F, .03F, .10F, .26F};
    for (int i = 0; i < 4; ++i) {
        const float x = .26F + .175F*i;
        draw.AddRectFilled(point(x, fingertips[i]), point(x+.13F,.64F), color, .065F*size);
    }
    draw.AddLine(point(.13F,.45F), point(.40F,.80F), color, .17F*size);
    draw.AddCircleFilled(point(.13F,.45F), .085F*size, color);
}

inline void transformOptions(EditorSession& session, const EditorChrome::Observer& observe) {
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
    const auto unit = std::min(34.F * dpi, width / 25.F);
    const float height = 29.F * dpi;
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
        const ImVec2 origin{left, p.y + (height - size) * .5F};
        if (symbol == ui::Icon::Select) drawHand(origin, size, ImGui::GetColorU32(tint));
        else ui::drawIcon(symbol, origin, size, ImGui::GetColorU32(tint));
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
    const bool active = session.context().gizmoPivot() == EditorContext::GizmoPivot::Active;
    const auto toggleWidth = [&](const char* first, const char* second) {
        return std::max(ImGui::CalcTextSize(ui::tr(first)).x, ImGui::CalcTextSize(ui::tr(second)).x) + 16.F*dpi;
    };
    const float pivotWidth = toggleWidth("Pivot", "Center");
    const float spaceWidth = toggleWidth("Local", "Global");
    const bool collapse = padding + 5.62F*unit + 9*gap + pivotWidth + spaceWidth > middle;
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
            ImGui::EndPopup();
        }
    } else {
        auto x = padding;
        for (const auto& tool : transforms) {
            auto hint = std::string(ui::tr(tool.label)) + " (" + session.settings().get(tool.binding).get<std::string>() + ")";
            if (tool.mode == Mode::Select) hint += std::string("\n") + ui::tr("Drag to pan. Click to select a GameObject.");
            const bool selected = session.context().gizmoMode() == tool.mode;
            if (iconButton(x, unit, tool.id, tool.icon, hint, selected, lock, selected ? colors.accent : colors.text))
                setMode(tool.mode);
            x += unit + gap;
        }
    }
    float left = padding + (collapse ? 1 : 4) * (unit + gap);
    const auto toggle = [&](const char* id, float w, const char* current, const char* next,
                            const char* property, const char* value) {
        ImGui::SetCursorPos({left, top});
        ImGui::BeginDisabled(lock != nullptr);
        const auto label = std::string(ui::tr(current)) + "###" + id;
        if (ImGui::Button(label.c_str(), {w, height}))
            session.edit("viewport.gizmo-options", {{property, value}});
        observe(id);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", lock ? lock : ui::tr(next));
        ImGui::EndDisabled();
        left += w + gap;
    };
    // Preserve both switches on compact displays, even when the four tools fold.
    const float available = std::max(2.F, middle - left - 1.62F*unit - 5*gap);
    const float factor = std::min(1.F, available / (pivotWidth + spaceWidth));
    toggle("gizmo.pivot", pivotWidth*factor, active ? "Pivot" : "Center", active ? "Center" : "Pivot",
           "pivot", active ? "bounds" : "active");
    toggle("gizmo.space", spaceWidth*factor, world ? "Global" : "Local", world ? "Local" : "Global",
           "space", world ? "local" : "world");
    if (iconButton(left, unit, "gizmo.snap", ui::Icon::Snap, ui::tr("Grid Snap"),
                   snap, lock, snap ? colors.accent : colors.text)) toggleSnap();
    if (iconButton(left + unit + gap, unit*.62F, "gizmo.options", ui::Icon::Down,
                   ui::tr("Grid Snap Settings"), false, lock, colors.muted))
        ImGui::OpenPopup("snap-settings");
    if (ImGui::BeginPopup("snap-settings")) {
        transformOptions(session, observe);
        ImGui::EndPopup();
    }

    const bool running = session.playing();
    const bool paused = EditorChrome::enabled(session, EditorCommand::Resume);
    // Keep input instructions out of the rendered image, including layered 2D previews.
    const char* inputHint = nullptr;
    if (auto* game = running && !paused && !session.editCameraActive() ? session.game() : nullptr) {
        if (!game->input().focused())
            inputHint = ui::tr(game->hasCamera() ? "点击游戏画面捕获鼠标" : "点击游戏画面聚焦输入");
        else if (game->hasCamera()) inputHint = ui::tr("按 Esc 释放鼠标");
    }
    auto x = middle;
    const auto execute = [&](EditorCommand command) {
        if (notifications) notifications->execute(session, command);
        else static_cast<void>(session.execute(command));
    };
    const auto playButton = [&](const char* id, const char* label, ui::Icon icon, EditorCommand command,
                                bool selected, ImVec4 tint) {
        std::string hint = ui::tr(label);
        if (command == EditorCommand::Stop) {
            hint += std::string("\n") + ui::tr("Play Mode changes are temporary");
            if (inputHint) hint += std::string("\n") + inputHint;
        }
        if (iconButton(x, unit, id, icon, hint, selected, EditorChrome::disabledReason(session, command), tint))
            execute(command);
        x += unit + gap;
    };
    if (running) playButton("stop", "Stop", ui::Icon::Stop, EditorCommand::Stop, true, colors.error);
    else playButton("play", "Play", ui::Icon::Play, EditorCommand::Play, false, colors.accent);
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
    const auto hint = std::string(ui::tr("Search")) + " (Ctrl+K)";
    const auto* layout = ui::tr("Layout");
    const auto room = width - padding - x - 3*gap;
    const auto layoutWidth = ImGui::CalcTextSize(layout).x + 38.F*dpi;
    const auto fullSearch = ImGui::CalcTextSize(hint.c_str()).x + 38.F*dpi;
    const bool showLayout = room >= layoutWidth + unit;
    const bool showSearch = room >= layoutWidth + fullSearch;
    const auto layoutX = width - padding - (showLayout ? layoutWidth : unit);
    const auto searchWidth = showSearch ? fullSearch : unit;
    const float searchX = layoutX - gap*2 - searchWidth;
    if (running) {
        const auto* message = inputHint ? inputHint : ui::tr("Play Mode changes are temporary");
        const auto textSize = ImGui::CalcTextSize(message);
        if (x + 2*padding + textSize.x <= searchX) {
            ImGui::SetCursorPos({x + padding, top + (height - textSize.y) * .5F});
            ImGui::TextUnformatted(message);
        }
    }
    if (iconButton(searchX, searchWidth, "menu.commands", ui::Icon::Search,
                   hint, false, actions ? nullptr : ui::tr("当前窗口不支持此操作。"), colors.text,
                   showSearch ? hint.c_str() : nullptr))
        actions->palette.requestOpen();
    if (iconButton(layoutX, showLayout ? layoutWidth : unit, "toolbar.layout", ui::Icon::Down,
                   layout, false, nullptr, colors.text, showLayout ? layout : nullptr))
        ImGui::OpenPopup("layouts");
    if (ImGui::BeginPopup("layouts")) {
        layoutMenu(session, observe);
        ImGui::EndPopup();
    }
}
} // namespace azurerender::studio
