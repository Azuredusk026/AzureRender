#pragma once

#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender::ui {

template<class Observe, class Draw>
void advancedInfo(const std::string& id, const Observe& observe, const Draw& draw) {
    ImGui::PushID(id.c_str());
    const bool open = ImGui::CollapsingHeader(tr("高级信息"));
    observe(id);
    if (open) draw();
    ImGui::PopID();
}

template<class Observe, class Copy>
void readOnlyInfo(const char* label, const std::string& value, const std::string& copyId,
                  const Observe& observe, const Copy& copy) {
    if (value.empty()) return;
    ImGui::PushID(copyId.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    const auto* caption = tr("复制");
    ui::nextToolbarItem(buttonWidth(caption));
    if (ui::button(caption)) copy(value);
    observe(copyId);
    ImGui::TextWrapped("%s", value.c_str());
    ImGui::PopID();
}

template<class Observe, class Copy>
void identityMenu(const char* label, const std::string& value, const std::string& prefix,
                  const Observe& observe, const Copy& copy) {
    if (ImGui::BeginMenu(tr("高级信息"))) {
        ImGui::TextDisabled("%s", label);
        ImGui::TextUnformatted(value.c_str());
        if (ImGui::MenuItem(tr("复制标识"))) copy(value);
        observe(prefix + ".copy-id");
        ImGui::EndMenu();
    }
    observe(prefix + ".advanced");
}

} // namespace azurerender::ui
