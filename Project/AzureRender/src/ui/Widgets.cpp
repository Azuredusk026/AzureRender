#include "ui/localization/Localization.hpp"
#include <cstring>
#include <vector>
#include "Widgets.hpp"
#include "UiScopes.hpp"
#include <algorithm>
#include <map>
#include <cctype>
namespace azurerender::ui {

bool combo(const char* label,int* current,const char* items){
    std::vector<const char*> translated;
    for(const char* item=items;*item;item+=std::strlen(item)+1)translated.push_back(tr(item));
    return ImGui::Combo(tr(label),current,translated.data(),static_cast<int>(translated.size()));
}
bool inputText(const char* label,std::string& value,ImGuiInputTextFlags flags) {
    const auto resize=[](ImGuiInputTextCallbackData* data)->int {
        auto& text=*static_cast<std::string*>(data->UserData);text.resize(static_cast<std::size_t>(data->BufTextLen));data->Buf=text.data();return 0;
    };
    return ImGui::InputText(label,value.data(),value.capacity()+1,flags|ImGuiInputTextFlags_CallbackResize,resize,&value);
}
bool inputTextMultiline(const char* label,std::string& value,ImVec2 size) {
    const auto resize=[](ImGuiInputTextCallbackData* data)->int {
        auto& text=*static_cast<std::string*>(data->UserData);text.resize(static_cast<std::size_t>(data->BufTextLen));data->Buf=text.data();return 0;
    };
    return ImGui::InputTextMultiline(label,value.data(),value.capacity()+1,size,ImGuiInputTextFlags_CallbackResize,resize,&value);
}
bool disabledHint(bool disabled, const char* reason) {
    if (!disabled || !reason || !*reason || !ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        return false;
    ImGui::SetTooltip("%s", reason);
    return true;
}
bool button(const char* label,const ButtonOptions& options) {
    const auto theme=ThemeTokens::dark();ScopedStyle style;
    const bool filled=!options.selected&&(options.variant==ButtonVariant::Primary||options.variant==ButtonVariant::Danger);
    style.color(ImGuiCol_Button,options.selected?theme.selected:options.variant==ButtonVariant::Primary?theme.accent:options.variant==ButtonVariant::Danger?theme.error:theme.control)
        .color(ImGuiCol_ButtonHovered,options.selected?theme.selectedHover:filled?theme.accent:theme.hover)
        .color(ImGuiCol_ButtonActive,filled?theme.accent:theme.selected);
    if(options.selected)style.color(ImGuiCol_Border,theme.accent);
    if(filled)style.color(ImGuiCol_Text,theme.recessed);
    ScopedDisabled disabled(options.disabled);const auto clicked=ImGui::Button(label,options.size);
    if (const auto* reason = ScopedDisabled::reason()) disabledHint(true, reason);
    else if (!options.tooltip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", options.tooltip.c_str());
    return clicked;
}
void propertyRow(const char* label,const UiMetrics& metrics,const std::function<void()>& draw) {
    ScopedId id(label);ImGui::TextUnformatted(tr(label));ImGui::SameLine(metrics.propertyLabelWidth);ImGui::SetNextItemWidth(-1);draw();
}

EmptyStateAction emptyStateCard(const EmptyStateCardSpec& spec) {
    const auto avail = ImGui::GetContentRegionAvail();
    const auto start = ImGui::GetCursorPos();
    const auto& style = ImGui::GetStyle();
    const float font = ImGui::GetFontSize();
    const float width = std::max(1.F, std::min(avail.x, 32 * font));
    const float inner = std::max(1.F, width - 2 * style.WindowPadding.x - 2);
    const bool secondary = !spec.secondary.empty();
    const auto primaryWidth = buttonWidth(spec.primary.c_str());
    const auto secondaryWidth = secondary ? buttonWidth(spec.secondary.c_str()) + style.ItemSpacing.x : 0.F;
    const bool stack = secondary && primaryWidth + secondaryWidth > inner;
    const auto textHeight = [&](const std::string& text) {
        return ImGui::CalcTextSize(text.c_str(), nullptr, false, inner).y + style.ItemSpacing.y;
    };
    const float height = std::max(1.F, std::min(avail.y, 2 * style.WindowPadding.y + 4 +
        textHeight(spec.title) + textHeight(spec.description) + ImGui::GetFrameHeight() +
        (stack ? ImGui::GetFrameHeightWithSpacing() : 0.F)));
    ImGui::SetCursorPos({start.x + std::max(0.F, (avail.x - width) * .5F),
                         start.y + std::max(0.F, (avail.y - height) * .5F)});
    EmptyStateAction action = EmptyStateAction::None;
    ScopedStyle colors;
    colors.color(ImGuiCol_ChildBg, ThemeTokens::dark().recessed);
    if (ImGui::BeginChild("##empty-state", {width, height}, ImGuiChildFlags_Borders)) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextUnformatted(spec.title.c_str());
        ImGui::TextDisabled("%s", spec.description.c_str());
        ImGui::PopTextWrapPos();
        const float space = ImGui::GetContentRegionAvail().x;
        if (!stack) ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
            std::max(0.F, (space - primaryWidth - secondaryWidth) * .5F));
        const ImVec2 size{stack || primaryWidth > space ? -1.F : 0.F, 0};
        if (button(spec.primary.c_str(), {ButtonVariant::Primary, false, spec.primaryDisabled, spec.primaryTooltip, size}))
            action = EmptyStateAction::Primary;
        if (secondary) {
            if (!stack) ImGui::SameLine();
            ScopedId second(1);
            if (button(spec.secondary.c_str(), {ButtonVariant::Default, false, spec.secondaryDisabled, spec.secondaryTooltip, size}))
                action = EmptyStateAction::Secondary;
        }
    }
    ImGui::EndChild();
    ImGui::SetCursorPosY(start.y + std::max(0.F, avail.y));
    ImGui::Dummy({0, 0});
    return action;
}

AssetBindingAction assetBindingBar(const AssetBindingBarSpec& spec) {
    ScopedId scope("##asset-binding");
    const bool zh = language() == Language::Chinese;
    const auto asset = std::string(zh ? "资产: " : "Asset: ") + spec.asset + (spec.dirty ? " *" : "");
    const auto binding = std::string(zh ? "绑定至: " : "Bound to: ") +
        (spec.boundTo.empty() ? (zh ? "未绑定" : "Unbound") : spec.boundTo);
    const char* ping = zh ? "定位" : "Ping";
    const char* save = zh ? "保存" : "Save";
    const float space = ImGui::GetContentRegionAvail().x - buttonWidth(ping) - buttonWidth(save) -
                        3 * ImGui::GetStyle().ItemSpacing.x;
    const float width = std::max(1.F, space * .5F);
    AssetBindingAction action = AssetBindingAction::None;
    const auto pos = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetFrameHeight();
    ImGui::Dummy({width, height});
    auto& draw = *ImGui::GetWindowDrawList();
    draw.PushClipRect(pos, {pos.x + width, pos.y + height}, true);
    draw.AddText({pos.x, pos.y + ImGui::GetStyle().FramePadding.y}, ImGui::GetColorU32(ImGuiCol_Text), asset.c_str());
    draw.PopClipRect();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", asset.c_str());
    ImGui::SameLine();
    if (button(binding.c_str(), {ButtonVariant::Toolbar, false, spec.boundTo.empty(), binding, {width, 0}}))
        action = AssetBindingAction::SelectObject;
    ImGui::SameLine();
    if (button(ping, {ButtonVariant::Toolbar, false, spec.asset.empty()})) action = AssetBindingAction::Ping;
    ImGui::SameLine();
    if (button(save, {ButtonVariant::Toolbar, false, spec.asset.empty()})) action = AssetBindingAction::Save;
    if (action == AssetBindingAction::SelectObject && spec.selectObject) spec.selectObject();
    return action;
}

std::optional<std::string> nodeCreateMenu(const char* id, const std::vector<NodeCreateEntry>& entries,
                                          std::string& searchFilter) {
    ScopedId scope(id);
    const bool zh = language() == Language::Chinese;
    ImGui::TextUnformatted(zh ? "创建节点..." : "Create Node...");
    const float width = 21 * ImGui::GetFontSize();
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(width);
    const bool changed = inputText("##search", searchFilter);
    const bool accept = ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
    const auto matches = [&](const std::string& text) {
        return std::search(text.begin(), text.end(), searchFilter.begin(), searchFilter.end(),
            [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) != text.end();
    };
    std::map<std::string, std::vector<const NodeCreateEntry*>> groups;
    for (const auto& entry : entries)
        if (searchFilter.empty() || matches(entry.label) || matches(entry.category) || matches(entry.id))
            groups[entry.category].push_back(&entry);

    std::optional<std::string> selected;
    if (accept && !groups.empty()) selected = groups.begin()->second.front()->id;
    ImGui::SetNextWindowSizeConstraints({width, 0}, {width, 10 * ImGui::GetTextLineHeightWithSpacing()});
    if (ImGui::BeginChild("##entries", {width, 0},
                          ImGuiChildFlags_AutoResizeY)) {
        if (changed) ImGui::SetScrollY(0);
        if (groups.empty()) ImGui::TextDisabled("%s", zh ? "没有匹配的节点" : "No matching nodes");
        for (const auto& [category, items] : groups) {
            if (!category.empty()) ImGui::SeparatorText(category.c_str());
            for (const auto* entry : items) {
                ScopedId item(entry->id.c_str());
                if (ImGui::Selectable(entry->label.c_str())) selected = entry->id;
            }
        }
    }
    ImGui::EndChild();
    if (selected) ImGui::CloseCurrentPopup();
    return selected;
}
}
