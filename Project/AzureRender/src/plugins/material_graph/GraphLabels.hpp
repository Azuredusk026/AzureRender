#pragma once
#include "ui/localization/Localization.hpp"
#include <imgui.h>
#include <string>

namespace azurerender::material_graph {
inline const char* caption(const char* english,const char* traditional) {
    return ui::tr(ui::language()==ui::Language::English ? english : traditional);
}
inline void hint(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s",text);
}
const char* nodeTitle(const std::string& kind);
const char* nodeHint(const std::string& kind);
}
