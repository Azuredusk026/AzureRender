#pragma once
#include "Panel.hpp"
#include "../layout/Canvas.hpp"

namespace azurerender::ui_editor {
bool input(const PanelView&, const char* label, const std::string& widget, std::string& value,
           const std::string& hint = {}, bool multiline = false);
void inspectStyles(const PanelView&, Canvas&, const Measurement*, const UiDocumentModel&);
void inspectAtlas(const PanelView&, const Element&);
} // namespace azurerender::ui_editor
