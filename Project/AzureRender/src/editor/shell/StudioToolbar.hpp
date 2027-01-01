#pragma once
#include "EditorActions.hpp"
#include "LayoutMenu.hpp"
#include "runtime/GameRuntime.hpp"
#include "ui/Icons.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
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
    const auto metrics = ui::UiMetrics::fromScale(dpi);
    const float width = ImGui::GetWindowWidth();
    const float unit = std::max(1.F, std::floor(std::min(32.F * dpi, width / 24.F)));
    const float arrow = std::ceil(unit * .56F);
    const float height = metrics.controlHeight;
    const float gap = std::round(2.F * dpi);
    const float padding = metrics.padding;
    const float top = std::floor((ImGui::GetWindowHeight() - height) * .5F);
    const float transport = 3 * unit + arrow;
    const float middle = std::floor((width - transport) * .5F);
    const auto iconButton = [&](float x, float w, const char* id, ui::Icon symbol, const std::string& hint,
                                bool selected, const char* reason, ImVec4 tint, const char* text = nullptr,
                                int segment = -1) {
        ImGui::SetCursorPos({x, top});
        ui::ScopedId scope(id);
        ui::ScopedDisabled disabled(reason != nullptr);
        const bool clicked = segment >= 0
            ? ui::segmentButton("##icon", segment, int(std::size(transforms)), selected, {w, height})
            : ui::button("##icon", {ui::ButtonVariant::Toolbar, selected, false, {}, {w, height}});
        observe(id);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", reason ? reason : hint.c_str());
        const auto p = ImGui::GetItemRectMin();
        const float size = std::floor(std::min(14.F * dpi, std::min(height, w) * .76F));
        const float space = text ? ImGui::CalcTextSize(text).x + 5.F * dpi : 0.F;
        const bool trailing = text && symbol == ui::Icon::Down;
        const float left = std::floor(p.x + (w - size - space) * .5F);
        const ImVec2 origin{left + (trailing ? space : 0.F), std::floor(p.y + (height - size) * .5F)};
        if (symbol == ui::Icon::Select) drawHand(origin, size, ImGui::GetColorU32(tint));
        else ui::drawIcon(symbol, origin, size, ImGui::GetColorU32(tint));
        if (text) {
            const auto ink = segment >= 0 && !selected && !ImGui::IsItemHovered() ? colors.muted : tint;
            ImGui::GetWindowDrawList()->AddText({trailing ? left : left + size + 5.F*dpi,
                std::floor(p.y + (height - ImGui::GetFontSize()) * .5F)}, ImGui::GetColorU32(ink), text);
        }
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
        return std::max(ui::buttonWidth(ui::tr(first)), ui::buttonWidth(ui::tr(second)));
    };
    const float pivotWidth = toggleWidth("Pivot", "Center");
    const float spaceWidth = toggleWidth("Local", "Global");
    const float toolsRoom = middle - 3 * padding - pivotWidth - spaceWidth - unit - arrow - 2 * gap;
    const bool showKeys = toolsRoom >= 4 * 40.F * dpi;
    const float toolWidth = showKeys ? std::floor(40 * dpi) : unit;
    const bool collapse = toolsRoom < 4 * toolWidth;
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
        for (int i = 0; i < int(std::size(transforms)); ++i) {
            const auto& tool = transforms[i];
            const auto key = session.settings().get(tool.binding).get<std::string>();
            auto hint = std::string(ui::tr(tool.label)) + " (" + key + ")";
            if (tool.mode == Mode::Select) hint += std::string("\n") + ui::tr("Drag to pan. Click to select a GameObject.");
            const bool selected = session.context().gizmoMode() == tool.mode;
            if (iconButton(padding + i * toolWidth, toolWidth, tool.id, tool.icon, hint, selected, lock,
                           selected ? colors.primaryText : colors.text, showKeys && key.size() == 1 ? key.c_str() : nullptr, i))
                setMode(tool.mode);
        }
    }
    float left = 2 * padding + (collapse ? unit : 4 * toolWidth);
    const auto toggle = [&](const char* id, float w, const char* current, const char* next,
                            const char* property, const char* value) {
        ImGui::SetCursorPos({left, top});
        const auto label = std::string(ui::tr(current)) + "###" + id;
        if (ui::button(label.c_str(), {ui::ButtonVariant::Toolbar, false, lock != nullptr,
                                      lock ? lock : ui::tr(next), {w, height}}))
            session.edit("viewport.gizmo-options", {{property, value}});
        observe(id);
        left += w + gap;
    };
    // Preserve both switches on compact displays, even when the four tools fold.
    const float available = std::max(2.F, middle - left - unit - arrow - padding - 2 * gap);
    const float factor = std::min(1.F, available / (pivotWidth + spaceWidth));
    toggle("gizmo.pivot", pivotWidth*factor, active ? "Pivot" : "Center", active ? "Center" : "Pivot",
           "pivot", active ? "bounds" : "active");
    toggle("gizmo.space", spaceWidth*factor, world ? "Global" : "Local", world ? "Local" : "Global",
           "space", world ? "local" : "world");
    if (iconButton(left, unit, "gizmo.snap", ui::Icon::Snap, ui::tr("Grid Snap"),
                   snap, lock, snap ? colors.selectedText : colors.text)) toggleSnap();
    if (iconButton(left + unit, arrow, "gizmo.options", ui::Icon::Down,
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
    const auto origin = ImGui::GetWindowPos();
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({origin.x + x, origin.y + top}, {origin.x + x + transport, origin.y + top + height},
                        ImGui::GetColorU32(colors.control), height * .36F);
    for (const float offset : {unit + arrow, 2 * unit + arrow}) {
        const float split = origin.x + x + offset;
        draw->AddRectFilled({split, origin.y + top + 4*dpi}, {split + 1, origin.y + top + height - 4*dpi},
                            ImGui::GetColorU32(colors.toolbar));
    }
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
        x += unit;
    };
    if (running) playButton("stop", "Stop", ui::Icon::Stop, EditorCommand::Stop, true, colors.error);
    else playButton("play", "Play", ui::Icon::Play, EditorCommand::Play, false, colors.primaryText);
    const auto* reason = EditorChrome::disabledReason(session, EditorCommand::Simulate);
    if (iconButton(x, arrow, "play.options", ui::Icon::Down, ui::tr("预览模式"), false, reason, colors.muted))
        ImGui::OpenPopup("play-options");
    if (ImGui::BeginPopup("play-options")) {
        if (ImGui::MenuItem(ui::tr("模拟"), nullptr, false, !reason)) execute(EditorCommand::Simulate);
        observe("simulate");
        ui::disabledHint(reason != nullptr, reason);
        ImGui::EndPopup();
    }
    x += arrow;
    if (paused) playButton("resume", "继续", ui::Icon::Play, EditorCommand::Resume, true, colors.selectedText);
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
