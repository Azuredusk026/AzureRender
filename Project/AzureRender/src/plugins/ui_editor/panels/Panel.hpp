#pragma once
#include "../UiDocument.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/localization/Localization.hpp"
#include <imgui.h>

namespace azurerender {
struct EditorPluginContext;
namespace ui_editor {
struct PanelView {
    EditorSession& session;
    UiDocument& doc;
    const EditorPanelUi& ui;
    ImGuiTextFilter& filter;
    bool run(const std::string& action, Json args = Json::object(), std::string merge = {}) const;
    bool button(const char* label, const std::string& name, bool enabled = true, ImVec2 size = {}) const;
};

using Draw = void (*)(const PanelView&);
void registerPanel(EditorPluginContext&, std::string id, std::string title, Draw);
void hierarchy(const PanelView&);
void builder(const PanelView&, const std::string& panel);
void drawPalette(const PanelView&);
void mockPanel(const PanelView&);
void inspector(const PanelView&);
} // namespace ui_editor
} // namespace azurerender
