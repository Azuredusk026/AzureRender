#pragma once
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <string_view>

namespace azurerender::vfx_editor {
inline const char* caption(const char* english, const char* traditional) {
    const auto* text = ui::tr(english);
    return ui::language() == ui::Language::TraditionalChinese && std::string_view(text) == english ?
        ui::tr(traditional) : text;
}

inline void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", ui::ScopedDisabled::reason() ? ui::ScopedDisabled::reason() : text);
}

template<class Draw>
void property(const EditorPanelUi& view, const char* field, const char* label, Draw draw, const char* tip = nullptr) {
    ui::ScopedId id(field);
    if (!ImGui::BeginTable("##property", 2, ImGuiTableFlags_NoSavedSettings |
            ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX)) return;
    ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch, .32F);
    ImGui::TableSetupColumn("##control", ImGuiTableColumnFlags_WidthStretch, .68F);
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("%s", label);
    view.observe(std::string("vfx.label.") + field);
    if (tip) hint(tip);
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-1);
    draw();
    view.observe(std::string("vfx.") + field);
    if (tip) hint(tip);
    ImGui::EndTable();
}
} // namespace azurerender::vfx_editor
