#include "Widgets.hpp"
#include "UiScopes.hpp"
#include "ui/localization/Localization.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>

namespace azurerender::ui {
namespace {
float scale() { return ImGui::GetStyle().FontScaleDpi; }

// Keep the tools aligned with the content column. At the top of a panel
// extend only the strip background into the horizontal window padding.
ImRect stripRect(float height) {
    const auto* window = ImGui::GetCurrentWindow();
    const auto start = ImGui::GetCursorScreenPos();
    const float width = std::max(1.F, ImGui::GetContentRegionAvail().x);
    const bool first = !ImGui::GetCurrentTable() && start.y == window->DC.CursorStartPos.y &&
                       start.x == window->DC.CursorStartPos.x;
    const float y = first ? start.y - window->WindowPadding.y : start.y;
    height = std::max(height, ImGui::GetFrameHeight() + 1.F);
    const ImRect row(start.x, y, start.x + width, y + height);
    const float inset = first ? window->WindowPadding.x : 0.F;
    const auto t = ThemeTokens::dark();
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled({row.Min.x - inset, y}, {row.Max.x + inset, row.Max.y}, ImGui::GetColorU32(t.toolbar));
    draw->AddRectFilled({row.Min.x - inset, row.Max.y - 1}, {row.Max.x + inset, row.Max.y},
                        ImGui::GetColorU32(t.divider));
    return row;
}

float toolTop(const ImRect& row) {
    return std::floor(row.Min.y + (row.GetHeight() - ImGui::GetFrameHeight()) * .5F);
}

// Transparent, auto-sized tool rows can sit over arbitrary scene colours.
// Give the row a single backing plate while keeping each tool transparent.
void overlayStrip(const ThemeTokens& t) {
    auto* window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !(window->Flags & ImGuiWindowFlags_NoBackground) ||
        !(window->ChildFlags & ImGuiChildFlags_AutoResizeX) ||
        window->Size.y > ImGui::GetFrameHeight() + 1 ||
        window->DC.CursorPos.x != window->DC.CursorStartPos.x ||
        window->DC.CursorPos.y != window->DC.CursorStartPos.y) return;
    auto background = t.toolbar;
    background.w = .92F;
    window->DrawList->AddRectFilled(window->InnerRect.Min, window->InnerRect.Max,
                                    ImGui::GetColorU32(background), ImGui::GetStyle().FrameRounding);
}
}

void pushBoldFont(float baseSize) {
    const auto* ctx = ImGui::GetCurrentContext();
    if (!ctx || !ctx->WithinFrameScope || !ctx->Font) return;
    ImFont* face = nullptr;
    for (auto* font : ctx->IO.Fonts->Fonts) {
        if (std::strcmp(font->GetDebugName(), boldFontName) == 0) {
            face = font;
            break;
        }
    }
    ImGui::PushFont(face, baseSize);
}

void popBoldFont() {
    const auto* ctx = ImGui::GetCurrentContext();
    if (ctx && ctx->WithinFrameScope && !ctx->FontStack.empty()) ImGui::PopFont();
}

namespace {
void fieldOutline(bool popupOpen, bool square = false) {
    if (!ImGui::IsItemVisible()) return;
    const auto& context = *ImGui::GetCurrentContext();
    // Native text and scalar fields exclude the label from NavRect. A checkbox
    // also accepts a click on its label, but only the square receives a stroke.
    auto rect = context.LastItemData.NavRect;
    if (square) {
        rect.Max.x = rect.Min.x + ImGui::GetFrameHeight();
        rect.Max.y = rect.Min.y + ImGui::GetFrameHeight();
    }
    // ImGui assigns an implicit navigation ID even before the user focuses a field.
    const bool focused = popupOpen || ImGui::IsItemActive() ||
                         (context.NavCursorVisible && ImGui::IsItemFocused());
    const auto color = ThemeTokens::dark().fieldStroke(ImGui::IsItemHovered(), focused);
    ImGui::GetWindowDrawList()->AddRect(rect.Min, rect.Max, ImGui::GetColorU32(color),
                                        ImGui::GetStyle().FrameRounding);
}
}

FieldFrame::FieldFrame() {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.F);
}

FieldFrame::~FieldFrame() {
    ImGui::PopStyleVar();
    fieldOutline(popupOpen);
}

bool checkbox(const char* id, bool* value, bool mixed) {
    const auto t = ThemeTokens::dark();
    const auto fill = *value || mixed ? t.accent : t.recessed;
    ScopedStyle style;
    style.color(ImGuiCol_FrameBgHovered, fill).color(ImGuiCol_FrameBgActive, fill)
         .color(ImGuiCol_FrameBg, t.recessed).color(ImGuiCol_CheckboxSelectedBg, t.accent)
         .color(ImGuiCol_CheckMark, t.primaryText)
         .variable(ImGuiStyleVar_FrameBorderSize, 0.F);
    ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
    const bool changed = ImGui::Checkbox(id, value);
    ImGui::PopItemFlag();
    fieldOutline(false, true);
    return changed;
}

// The filter implementation in Feedback.cpp owns the input buffer and rebuild.
bool searchField(const char*, const char*, ImGuiTextFilter&, float);
bool searchField(const char* id, const char* hint, ImGuiTextFilter& filter, std::optional<float> width) {
    const float requested = width.value_or(-1.F);
    ImGui::SetNextItemWidth(requested);
    const float available = ImGui::CalcItemWidth() - 2 * ImGui::GetStyle().FramePadding.x;
    const bool compact = hint && ImGui::CalcTextSize(hint).x > available;
    // Automatic keyboard focus in a popup uses the same single outline.
    ScopedStyle style;
    style.color(ImGuiCol_NavCursor, {0, 0, 0, 0});
    FieldFrame frame;
    const bool changed = searchField(id, compact ? tr("Search") : hint, filter, requested);
    if (compact && !filter.IsActive() && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
        ImGui::SetTooltip("%s", hint);
    return changed;
}

bool combo(const char* label,int* current,const char* items){
    std::vector<const char*> translated;
    for(const char* item=items;*item;item+=std::strlen(item)+1)translated.push_back(tr(item));
    FieldFrame frame;
    const bool changed = ImGui::Combo(tr(label),current,translated.data(),static_cast<int>(translated.size()));
    frame.popupOpen = ImGui::IsPopupOpen(ImHashStr("##ComboPopup", 0, ImGui::GetItemID()), ImGuiPopupFlags_None);
    return changed;
}
bool inputText(const char* label,std::string& value,ImGuiInputTextFlags flags) {
    const auto resize=[](ImGuiInputTextCallbackData* data)->int {
        auto& text=*static_cast<std::string*>(data->UserData);text.resize(static_cast<std::size_t>(data->BufTextLen));data->Buf=text.data();return 0;
    };
    FieldFrame frame;
    return ImGui::InputText(label,value.data(),value.capacity()+1,flags|ImGuiInputTextFlags_CallbackResize,resize,&value);
}
bool inputTextMultiline(const char* label,std::string& value,ImVec2 size) {
    const auto resize=[](ImGuiInputTextCallbackData* data)->int {
        auto& text=*static_cast<std::string*>(data->UserData);text.resize(static_cast<std::size_t>(data->BufTextLen));data->Buf=text.data();return 0;
    };
    FieldFrame frame;
    return ImGui::InputTextMultiline(label,value.data(),value.capacity()+1,size,ImGuiInputTextFlags_CallbackResize,resize,&value);
}
bool disabledHint(bool disabled, const char* reason) {
    if (!disabled || !reason || !*reason || !ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        return false;
    ImGui::SetTooltip("%s", reason);
    return true;
}
bool button(const char* label,const ButtonOptions& options) {
    const auto t = ThemeTokens::dark();
    if (options.variant == ButtonVariant::Toolbar) overlayStrip(t);
    ScopedStyle style;
    style.variable(ImGuiStyleVar_FrameBorderSize, 0.F);
    if (options.variant == ButtonVariant::Primary || options.variant == ButtonVariant::Danger) {
        const bool danger = options.variant == ButtonVariant::Danger;
        style.color(ImGuiCol_Button, danger ? t.danger : t.accent)
             .color(ImGuiCol_ButtonHovered, danger ? t.dangerHover : t.accentHover)
             .color(ImGuiCol_ButtonActive, danger ? t.danger : t.accent)
             .color(ImGuiCol_Text, t.primaryText);
    } else if (options.selected) {
        style.color(ImGuiCol_Button, t.selected)
             .color(ImGuiCol_ButtonHovered, t.selectedHover)
             .color(ImGuiCol_ButtonActive, t.selected)
             .color(ImGuiCol_Text, t.selectedText);
    } else {
        style.color(ImGuiCol_Button, options.variant == ButtonVariant::Toolbar ? ImVec4(0, 0, 0, 0) : t.control)
             .color(ImGuiCol_ButtonHovered, t.hover)
             .color(ImGuiCol_ButtonActive, t.selected);
    }
    ScopedDisabled disabled(options.disabled);
    const bool clicked = ImGui::Button(label, options.size);
    if (const auto* reason = ScopedDisabled::reason()) disabledHint(true, reason);
    else if (!options.tooltip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", options.tooltip.c_str());
    return clicked;
}

bool beginToolbarStrip(const char* id, float height) {
    const auto row = stripRect(height > 0 ? height : 28.F * scale());
    ImGui::PushID(id);
    ImGui::SetCursorScreenPos(row.Min);
    ImGui::BeginGroup();
    ImGui::Dummy(row.GetSize());
    const bool visible = ImGui::IsItemVisible();
    ImGui::PushClipRect(row.Min, {row.Max.x, row.Max.y - 1}, true);
    ImGui::SetCursorScreenPos({row.Min.x, toolTop(row)});
    ImGui::AlignTextToFramePadding();
    return visible;
}

void endToolbarStrip() {
    ImGui::PopClipRect();
    ImGui::EndGroup();
    ImGui::PopID();
}

void toolbarSeparator() {
    ImGui::SameLine();
    const auto p = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetFrameHeight();
    const float inset = std::floor(height * .15F);
    ImGui::GetWindowDrawList()->AddRectFilled({p.x, p.y + inset}, {p.x + 1, p.y + height - inset},
        ImGui::GetColorU32(ThemeTokens::dark().divider));
    ImGui::Dummy({1, height});
    ImGui::SameLine();
}

bool segmentButton(const char* label, int index, int count, bool selected, ImVec2 size) {
    ScopedId part(index);
    const auto& style = ImGui::GetStyle();
    const auto* end = ImGui::FindRenderedTextEnd(label);
    const auto text = ImGui::CalcTextSize(label, end);
    if (size.x == 0) size.x = std::max(ImGui::GetFrameHeight(), text.x + 2 * style.FramePadding.x);
    if (size.y == 0) size.y = ImGui::GetFrameHeight();
    const bool pressed = ImGui::InvisibleButton("##part", size, ImGuiButtonFlags_EnableNav);
    if (!ImGui::IsItemVisible()) return pressed;

    const bool hover = ImGui::IsItemHovered();
    const auto t = ThemeTokens::dark();
    const auto fill = selected ? (hover ? t.accentHover : t.accent) :
                      ImGui::IsItemActive() ? t.selected : hover ? t.hover : t.control;
    const auto ink = selected ? t.primaryText : hover ? t.text : t.muted;
    ImDrawFlags corners = 0;
    if (index == 0) corners |= ImDrawFlags_RoundCornersLeft;
    if (index == count - 1) corners |= ImDrawFlags_RoundCornersRight;
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(a, b, ImGui::GetColorU32(fill), style.FrameRounding,
                        corners ? corners : ImDrawFlags_RoundCornersNone);
    if (end != label) {
        draw->PushClipRect(a, b, true);
        draw->AddText({std::floor((a.x + b.x - text.x) * .5F), std::floor((a.y + b.y - text.y) * .5F)},
                      ImGui::GetColorU32(ink), label, end);
        draw->PopClipRect();
    }
    if (const auto* reason = ScopedDisabled::reason()) disabledHint(true, reason);
    return pressed;
}

bool segmentedControl(const char* id, const std::vector<const char*>& labels, int& current) {
    if (labels.empty()) return false;
    ScopedId group(id);
    const int count = static_cast<int>(labels.size());
    const int previous = current;
    ImGui::BeginGroup();
    {
        ScopedStyle style;
        style.variable(ImGuiStyleVar_ItemSpacing, {0, ImGui::GetStyle().ItemSpacing.y});
        for (int i = 0; i < count; ++i) {
            if (i) ImGui::SameLine();
            if (segmentButton(labels[i], i, count, previous == i)) current = i;
        }
    }
    ImGui::EndGroup();
    return current != previous;
}

void toolbarOverflowMenu(const char* id, const std::function<void()>& drawItems, const char* tooltip) {
    ScopedId scope(id);
    const float height = ImGui::GetFrameHeight();
    const bool clicked = button("##more", {ButtonVariant::Toolbar, false, !drawItems,
                                            tooltip ? tr(tooltip) : "", {height * 1.2F, height}});
    const auto a = ImGui::GetItemRectMin();
    const auto b = ImGui::GetItemRectMax();
    const auto color = ImGui::GetColorU32(drawItems ? ThemeTokens::dark().text : ThemeTokens::dark().muted);
    for (int i = -1; i <= 1; ++i)
        ImGui::GetWindowDrawList()->AddCircleFilled({(a.x + b.x) * .5F + i * height * .24F,
                                                      a.y + height * .5F}, height * .072F, color);
    if (clicked) ImGui::OpenPopup("##options");
    if (!ImGui::IsPopupOpen("##options")) return;
    const auto* viewport = ImGui::GetWindowViewport();
    const bool alignRight = a.x > viewport->GetWorkCenter().x;
    const bool above = b.y + 6 * height > viewport->WorkPos.y + viewport->WorkSize.y &&
                       a.y > viewport->GetWorkCenter().y;
    ImGui::SetNextWindowPos({alignRight ? b.x : a.x, above ? a.y - 2 * scale() : b.y + 2 * scale()},
                            ImGuiCond_Appearing, {alignRight ? 1.F : 0.F, above ? 1.F : 0.F});
    if (ImGui::BeginPopup("##options")) {
        if (drawItems) drawItems();
        else ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void propertyLabel(const char* label, const UiMetrics& metrics, const char* unit, bool mixed) {
    const auto start = ImGui::GetCursorScreenPos();
    const float width = metrics.propertyLabelWidth(ImGui::GetContentRegionAvail().x);
    const float height = ImGui::GetFrameHeight();
    const float right = start.x + std::max(0.F, width - metrics.spacing * .5F);
    const float y = start.y + ImGui::GetStyle().FramePadding.y;
    const char* symbol = unit && std::strcmp(unit, "deg") == 0 ? "°" : unit;
    const std::string caption = symbol && *symbol ? std::string(label) + " (" + symbol + ")" : label;
    const bool shortened = ImGui::CalcTextSize(caption.c_str()).x > right - start.x;
    ImGui::Dummy({width, height});
    if (ImGui::IsItemVisible() && right > start.x) {
        const auto* text = shortened ? label : caption.c_str();
        ScopedStyle style;
        style.color(ImGuiCol_Text, ThemeTokens::dark().muted);
        auto* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(start, {right, start.y + height}, true);
        ImGui::RenderTextEllipsis(draw, {start.x, y}, {right, start.y + height}, right,
                                  text, text + std::strlen(text), nullptr);
        draw->PopClipRect();
        if ((shortened || mixed) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s%s%s", caption.c_str(), mixed ? " · " : "", mixed ? tr("多个值") : "");
    }
    ImGui::SameLine(0, 0);
    ImGui::SetNextItemWidth(-1);
}

void propertyRow(const char* label,const UiMetrics& metrics,const std::function<void()>& draw) {
    ScopedId id(label);
    propertyLabel(tr(label), metrics);
    draw();
}

EmptyStateAction emptyStateCard(const EmptyStateCardSpec& spec) {
    const auto area = ImGui::GetContentRegionAvail();
    if (area.x <= 0 || area.y <= 0) return EmptyStateAction::None;
    const auto start = ImGui::GetCursorScreenPos();
    const auto t = ThemeTokens::dark();
    const auto& style = ImGui::GetStyle();
    const float dpi = scale();
    const float width = std::floor(std::min(area.x, 40 * ImGui::GetFontSize()));
    const float padding = std::floor(std::min(22 * dpi, width * .08F));
    const float inner = std::max(1.F, width - padding * 2);
    const float titleSize = style.FontSizeBase * 1.3F;
    pushBoldFont(titleSize);
    const auto title = ImGui::CalcTextSize(spec.title.c_str(), nullptr, false, inner);
    popBoldFont();
    const bool described = !spec.description.empty();
    const auto description = ImGui::CalcTextSize(spec.description.c_str(), nullptr, false, inner);
    const float primaryWidth = buttonWidth(spec.primary.c_str()) + 12 * dpi;
    const bool secondary = !spec.secondary.empty();
    const float secondaryWidth = secondary ? buttonWidth(spec.secondary.c_str()) + 12 * dpi : 0;
    const float total = primaryWidth + (secondary ? style.ItemSpacing.x + secondaryWidth : 0);
    const bool stack = secondary && total > inner;
    const float actionHeight = std::max(22 * dpi, ImGui::GetFrameHeight());
    const float content = title.y + (described ? 6 * dpi + description.y : 0) + 10 * dpi +
                          actionHeight + (stack ? actionHeight + style.ItemSpacing.y : 0.F);
    const float padY = std::clamp(std::floor((area.y - content) * .5F), 4 * dpi, 20 * dpi);
    const float height = std::min(area.y, std::ceil(content + 2 * padY));
    ImGui::SetCursorScreenPos({std::floor(start.x + (area.x - width) * .5F),
                                std::floor(start.y + (area.y - height) * .5F)});
    EmptyStateAction action = EmptyStateAction::None;
    ScopedStyle card;
    card.color(ImGuiCol_ChildBg, t.recessed)
        .variable(ImGuiStyleVar_ChildRounding, 6 * dpi)
        .variable(ImGuiStyleVar_WindowPadding, {padding, padY});
    if (ImGui::BeginChild("##empty-state", {width, height}, ImGuiChildFlags_AlwaysUseWindowPadding)) {
        const float space = ImGui::GetContentRegionAvail().x;
        const float x = ImGui::GetCursorPosX();
        const auto center = [&](float size) {
            ImGui::SetCursorPosX(x + std::max(0.F, std::floor((space - size) * .5F)));
        };
        pushBoldFont(titleSize);
        center(title.x);
        ImGui::PushTextWrapPos(x + space);
        ImGui::TextUnformatted(spec.title.c_str());
        popBoldFont();
        if (described) {
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 6 * dpi - style.ItemSpacing.y);
            center(description.x);
            ImGui::TextDisabled("%s", spec.description.c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 10 * dpi - style.ItemSpacing.y);
        const bool vertical = secondary && total > space;
        center(vertical ? space : total);
        const auto size = [&](float w) { return ImVec2{vertical ? space : std::min(space, w), actionHeight}; };
        if (button(spec.primary.c_str(), {ButtonVariant::Primary, false, spec.primaryDisabled,
                                          spec.primaryTooltip, size(primaryWidth)}))
            action = EmptyStateAction::Primary;
        if (secondary) {
            if (!vertical) ImGui::SameLine();
            ScopedId second(1);
            if (button(spec.secondary.c_str(), {ButtonVariant::Default, false, spec.secondaryDisabled,
                                                spec.secondaryTooltip, size(secondaryWidth)}))
                action = EmptyStateAction::Secondary;
        }
    }
    ImGui::EndChild();
    ImGui::SetCursorScreenPos({start.x, start.y + area.y});
    ImGui::Dummy({0, 0});
    return action;
}

AssetBindingAction assetBindingBar(const AssetBindingBarSpec& spec) {
    ScopedId scope("##asset-binding");
    const auto t = ThemeTokens::dark();
    const bool zh = language() == Language::Chinese;
    const bool tw = language() == Language::TraditionalChinese;
    const auto asset = std::string(tw ? "資產: " : zh ? "资产: " : "Asset: ") + (spec.dirty ? "* " : "") + spec.asset;
    const auto binding = std::string(tw ? "綁定至: " : zh ? "绑定至: " : "Bound to: ") +
        (spec.boundTo.empty() ? (tw ? "未綁定" : zh ? "未绑定" : "Unbound") : spec.boundTo);
    const char* ping = zh || tw ? "定位" : "Ping";
    const char* save = tr("Save");
    const auto row = stripRect(26 * scale());
    const auto& style = ImGui::GetStyle();
    const float gap = style.ItemSpacing.x;
    const float space = std::max(2.F, row.GetWidth() - buttonWidth(ping) - buttonWidth(save) - 3 * gap);
    const float width = std::floor(space * .5F);
    const float top = toolTop(row);
    const float height = ImGui::GetFrameHeight();
    AssetBindingAction action = AssetBindingAction::None;

    // Reserve the full row on the leading label so Save remains the last item.
    ImGui::SetCursorScreenPos(row.Min);
    ImGui::Dummy({width, row.GetHeight()});
    const float textY = top + style.FramePadding.y;
    const float right = row.Min.x + width;
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(row.Min, {right, row.Max.y}, true);
    ImGui::RenderTextEllipsis(draw, {row.Min.x, textY}, {right, row.Max.y}, right, asset.data(),
                             asset.data() + asset.size(), nullptr);
    draw->PopClipRect();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", asset.c_str());
    const auto next = [&](float x = 0) {
        ImGui::SameLine();
        ImGui::SetCursorScreenPos({x ? x : ImGui::GetCursorScreenPos().x, top});
    };
    const float chipWidth = std::min(space - width, std::max(132.F * scale(),
        ImGui::CalcTextSize(binding.c_str()).x + 24.F * scale()));
    next(right + gap + std::floor((space - width - chipWidth) * .5F));
    {
        ScopedStyle chip;
        chip.variable(ImGuiStyleVar_FrameRounding, height * .5F)
            .color(ImGuiCol_Button, t.recessed)
            .color(ImGuiCol_ButtonHovered, t.hover)
            .color(ImGuiCol_ButtonActive, t.selected)
            .color(ImGuiCol_Text, spec.boundTo.empty() ? t.muted : t.text)
            .variable(ImGuiStyleVar_FrameBorderSize, 0.F);
        if (spec.boundTo.empty()) chip.variable(ImGuiStyleVar_DisabledAlpha, 1.F);
        ScopedDisabled disabled(spec.boundTo.empty());
        if (ImGui::Button((binding + "###binding").c_str(), {chipWidth, height}))
            action = AssetBindingAction::SelectObject;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", ScopedDisabled::reason() ? ScopedDisabled::reason() : binding.c_str());
    }
    next(row.Min.x + space + 2 * gap);
    if (button(ping, {ButtonVariant::Toolbar, false, spec.asset.empty(), ping})) action = AssetBindingAction::Ping;
    next();
    if (button(save, {ButtonVariant::Toolbar, false, spec.asset.empty(), save})) action = AssetBindingAction::Save;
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
