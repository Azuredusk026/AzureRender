#pragma once

#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <string>

namespace azurerender::ui {

// The text is selectable for copying. Only a confirmed system picker changes the value.
template<class Observe>
bool pathField(const char* label, const std::string& value, const std::string& purpose,
               const Observe& observe, const std::string& fieldId = {}) {
    ImGui::PushID(purpose.c_str());
    ImGui::TextUnformatted(label);
    const auto* choose = tr("选择…");
    const auto button = buttonWidth(choose);
    const auto gap = ImGui::GetStyle().ItemSpacing.x;
    const auto room = ImGui::GetContentRegionAvail().x;
    const bool inlineButton = room > 2 * button + gap;
    ImGui::SetNextItemWidth(inlineButton ? room - button - gap : -1.F);
    auto text = value;
    ImGui::InputTextWithHint("##path", tr("尚未选择"), text.data(), text.size() + 1,
                             ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_AutoSelectAll);
    observe(fieldId.empty() ? purpose + ".path" : fieldId);
    if (!value.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", value.c_str());
    if (inlineButton) ImGui::SameLine();
    const bool pressed = ui::button(choose);
    observe(purpose + ".browse");
    ImGui::PopID();
    return pressed;
}

} // namespace azurerender::ui
