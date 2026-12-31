#pragma once
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>

namespace azurerender {

// Keep the drive and the last directories visible, including the document name.
// Split only at path separators so that a UTF-8 code point is never cut in half.
inline void recentProjectPath(const std::string& path) {
    const auto width = std::min(ImGui::GetContentRegionAvail().x, 38.F * ImGui::GetFontSize());
    auto text = path;
    const auto first = path.find_first_of("/\\");
    if (first != path.npos) {
        auto separator = first;
        while (ImGui::CalcTextSize(text.c_str()).x > width) {
            separator = path.find_first_of("/\\", separator + 1);
            if (separator == path.npos) break;
            text = path.substr(0, first + 1) + "…" + path.substr(separator);
        }
    }
    ImGui::TextDisabled("%s", text.c_str());
    if (ImGui::IsItemHovered()) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(42.F * ImGui::GetFontSize());
        ImGui::TextUnformatted(path.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

inline bool clearUnavailableButton(const nlohmann::json& projects) {
    const bool disabled = std::none_of(projects.begin(), projects.end(),
        [](const auto& project) { return !project.value("available", false); });
    const auto* label = ui::tr("清除所有失效记录");
    ui::nextToolbarItem(ui::buttonWidth(label));
    return ui::button(label, {ui::ButtonVariant::Default, false, disabled,
                             ui::tr(disabled ? "最近项目均可用。" : "仅移除失效记录，保留磁盘上的项目文件。")});
}

} // namespace azurerender
