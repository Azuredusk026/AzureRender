#pragma once

#include "ProjectTemplateCatalog.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#include <algorithm>
#include <imgui.h>

namespace azurerender {

// One picker for the startup window and for an open editor. The visible
// position is local UI state. Only the stable id crosses the command boundary.
template<class Observe>
const ProjectTemplate* drawProjectTemplatePicker(int& selected, const std::string& widget, Observe observe) {
    const auto& catalog = ProjectTemplateCatalog::current();
    const auto& rows = catalog.entries();
    if (rows.empty()) {
        ui::resultMessage(ui::tr("无法加载项目模板。请检查安装目录中的模板文件，仍可打开已有项目。"), true);
        observe(widget + ".unavailable");
        return nullptr;
    }
    const bool english = ui::language() == ui::Language::English;
    selected = std::clamp(selected, 0, static_cast<int>(rows.size()) - 1);
    ImGui::TextUnformatted(ui::tr("模板"));
    ImGui::BeginGroup();
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const auto& row = rows[i];
        const auto* label = (english ? row.labelEn : row.label).c_str();
        if (i) ui::nextToolbarItem(ui::buttonWidth(label));
        ImGui::PushID(row.id.c_str());
        ui::ButtonOptions options;
        options.selected = selected == i;
        if (ui::button(label, options)) selected = i;
        observe(widget + "." + row.id);
        ImGui::PopID();
    }
    ImGui::EndGroup();
    observe(widget);
    const auto& row = rows[selected];
    ImGui::TextWrapped("%s", (english ? row.descriptionEn : row.description).c_str());
    return &row;
}

} // namespace azurerender
