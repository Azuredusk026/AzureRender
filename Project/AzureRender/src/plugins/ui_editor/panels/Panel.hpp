#pragma once
#include "../UiDocument.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/localization/Localization.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#include <string_view>

namespace azurerender {
struct EditorPluginContext;
namespace ui_editor {
// Plugin-specific strings follow the editor language without changing the shared catalog.
inline const char* caption(const char* english, const char* traditional) {
    const auto* text = ui::tr(english);
    return ui::language() == ui::Language::TraditionalChinese && std::string_view(text) == english ?
        ui::tr(traditional) : text;
}

inline void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", ui::ScopedDisabled::reason() ? ui::ScopedDisabled::reason() : text);
}

struct PanelView {
    EditorSession& session;
    UiDocument& doc;
    const EditorPanelUi& ui;
    ImGuiTextFilter& filter;
    bool run(const std::string& action, Json args = Json::object(), std::string merge = {}) const;
    bool button(const char* label, const std::string& name, const char* tooltip,
                const char* disabled = nullptr, ImVec2 size = {},
                ui::ButtonVariant variant = ui::ButtonVariant::Default, bool selected = false) const;
    bool menuItem(const char* label, const std::string& name, const char* tooltip,
                  const char* disabled = nullptr, bool selected = false) const;

    template <typename DrawControl>
    void property(const std::string& name, const char* label, DrawControl draw) const {
        ui::ScopedId id(name.c_str());
        if (!ImGui::BeginTable("##property", 2, ImGuiTableFlags_NoSavedSettings |
                ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadOuterX)) return;
        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthStretch, .32F);
        ImGui::TableSetupColumn("##control", ImGuiTableColumnFlags_WidthStretch, .68F);
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", label);
        ui.observe("ui.label." + name);
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1);
        draw();
        ImGui::EndTable();
    }
};

using Draw = void (*)(const PanelView&);
void registerPanel(EditorPluginContext&, std::string id, std::string title, Draw);
void hierarchy(const PanelView&);
void hierarchyActions(const PanelView&);
void insertElement(const PanelView&);
void builder(const PanelView&, const std::string& panel);
void drawPalette(const PanelView&);
void mockPanel(const PanelView&);
void inspector(const PanelView&);
} // namespace ui_editor
} // namespace azurerender
