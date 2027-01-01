#pragma once

#include "EditorChrome.hpp"
#include "ui/localization/Localization.hpp"
#include <imgui.h>

namespace azurerender::studio {
inline void layoutMenu(EditorSession& session, const EditorChrome::Observer& observe) {
    constexpr struct { const char* id; const char* label; } presets[] = {
        {"authoring", "Default"}, {"debugging", "Debug"}, {"workbench", "Render Workbench"}};
    for (const auto& [id, label] : presets) {
        if (ImGui::MenuItem(ui::tr(label), nullptr, session.workspace().presetId() == id))
            session.edit("workspace.preset", {{"id", id}});
        observe(std::string("layout.") + id);
    }
    ImGui::Separator();
    if (ImGui::MenuItem(ui::tr("Reset Layout"))) EditorChrome::resetLayout(session);
    observe("menu.Reset Layout");
}
} // namespace azurerender::studio
