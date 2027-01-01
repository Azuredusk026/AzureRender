#include "EditorTheme.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include "ui/ThemeTokens.hpp"
#include "ui/UiMetrics.hpp"
#include <imgui_internal.h>
#include <algorithm>

namespace azurerender {
namespace {
// Apply the same density before ImGui measures dock tabs, including compact
// windows and project toolbars. A host can change these three values per frame.
void applyDensity(ImGuiContext* context, ImGuiContextHook*) {
    auto& style = context->Style;
    const float scale = style.FontScaleDpi;
    style.FramePadding = {6 * scale, 3 * scale};
    style.WindowPadding = {6 * scale, 6 * scale};
    style.ScrollbarSize = 11 * scale;
}
}

void EditorTheme::apply(float dpiScale) {
    auto* context = ImGui::GetCurrentContext();
    auto& style = context->Style;
    style = ImGuiStyle{};
    const auto t = ui::ThemeTokens::dark();
    const auto metrics = ui::UiMetrics::fromScale(std::clamp(dpiScale, .75F, 3.F));
    auto* c = style.Colors;
    c[ImGuiCol_Text] = t.text;
    c[ImGuiCol_TextDisabled] = t.muted;
    c[ImGuiCol_WindowBg] = c[ImGuiCol_ChildBg] = c[ImGuiCol_PopupBg] = t.surface;
    c[ImGuiCol_Border] = t.fieldBorder;
    c[ImGuiCol_Separator] = t.border;
    c[ImGuiCol_BorderShadow] = {0, 0, 0, 0};
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgCollapsed] = c[ImGuiCol_MenuBarBg] = t.recessed;
    c[ImGuiCol_TitleBgActive] = t.recessed;
    c[ImGuiCol_DockingEmptyBg] = t.recessed;
    c[ImGuiCol_DockingPreview] = t.accent;
    c[ImGuiCol_DockingPreview].w = .55F;

    c[ImGuiCol_FrameBg] = t.recessed;
    c[ImGuiCol_FrameBgHovered] = t.hover;
    c[ImGuiCol_FrameBgActive] = t.selected;
    c[ImGuiCol_CheckboxSelectedBg] = t.accent;
    c[ImGuiCol_CheckMark] = c[ImGuiCol_InputTextCursor] = t.primaryText;
    c[ImGuiCol_SliderGrabActive] = t.accentHover;
    c[ImGuiCol_SliderGrab] = t.accent;
    c[ImGuiCol_Button] = c[ImGuiCol_Header] = t.control;
    c[ImGuiCol_ButtonHovered] = c[ImGuiCol_HeaderHovered] = t.hover;
    c[ImGuiCol_ButtonActive] = c[ImGuiCol_HeaderActive] = t.selected;
    c[ImGuiCol_TextSelectedBg] = t.selectedHover;
    c[ImGuiCol_TextLink] = t.selectedText;
    c[ImGuiCol_TreeLines] = t.divider;
    c[ImGuiCol_UnsavedMarker] = t.warning;
    c[ImGuiCol_DragDropTarget] = t.accentHover;
    c[ImGuiCol_DragDropTargetBg] = t.selected;
    c[ImGuiCol_DragDropTargetBg].w = .35F;
    c[ImGuiCol_NavCursor] = t.accentHover;
    c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_ResizeGripHovered] = t.accent;
    c[ImGuiCol_SeparatorActive] = c[ImGuiCol_ResizeGripActive] = t.accentHover;
    c[ImGuiCol_ResizeGrip] = {0, 0, 0, 0};
    c[ImGuiCol_ScrollbarBg] = t.recessed;
    c[ImGuiCol_ScrollbarGrab] = t.hover;
    c[ImGuiCol_ScrollbarGrabHovered] = t.muted;
    c[ImGuiCol_ScrollbarGrabActive] = t.accentHover;
    c[ImGuiCol_TableHeaderBg] = t.control;
    c[ImGuiCol_TableBorderStrong] = t.border;
    c[ImGuiCol_TableBorderLight] = t.divider;
    c[ImGuiCol_TableRowBg] = {0, 0, 0, 0};
    c[ImGuiCol_TableRowBgAlt] = t.control;
    c[ImGuiCol_TableRowBgAlt].w = .40F;

    c[ImGuiCol_Tab] = c[ImGuiCol_TabDimmed] = t.recessed;
    c[ImGuiCol_TabSelected] = c[ImGuiCol_TabDimmedSelected] = t.surface;
    c[ImGuiCol_TabHovered] = t.hover;
    c[ImGuiCol_TabSelectedOverline] = t.accent;
    c[ImGuiCol_TabDimmedSelectedOverline] = t.selected;

    style.ItemSpacing = {6, 4};
    style.ItemInnerSpacing = {4, 4};
    style.FrameRounding = style.TabRounding = 3;
    style.WindowRounding = style.PopupRounding = 4;
    style.GrabRounding = 2;
    style.WindowBorderSize = 1;
    style.TabBorderSize = style.TabBarBorderSize = 0;
    style.FontSizeBase = 14;
    style.FontScaleDpi = metrics.scale;
    style.ScaleAllSizes(metrics.scale);
    // Native fields outside the widget library also get a single physical pixel.
    // Action buttons opt out locally, including toolbar and ghost variants.
    style.FrameBorderSize = 1.F;
    context->IO.ConfigDragClickToInputText = true;
    style.TabBarOverlineSize = std::max(1.F, metrics.scale);
    applyDensity(context, nullptr);
    for (const auto& hook : context->Hooks)
        if (hook.Callback == applyDensity) return;
    ImGuiContextHook hook;
    hook.Type = ImGuiContextHookType_NewFramePre;
    hook.Callback = applyDensity;
    ImGui::AddContextHook(context, &hook);
}
}
#else
namespace azurerender { void EditorTheme::apply(float){} }
#endif
