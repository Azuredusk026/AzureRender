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

const char* caption(const char* en, const char* tw, const char* zh) {
    return language() == Language::TraditionalChinese ? tw : language() == Language::Chinese ? zh : en;
}

// A popup has its own window and may outlive the enabled/visible state of its owner.
bool beginItemPopup(const char* id, bool available) {
    if (!ImGui::IsPopupOpen(id)) return false;
    const bool close = !available || !ImGui::IsItemVisible() || (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) ||
                       ImGui::GetIO().AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (!ImGui::BeginPopup(id)) return false;
    if (!close) return true;
    ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return false;
}

// ImGui buttons accept multiline labels, but do not wrap them automatically.
std::string wrapAction(const std::string& label, float width) {
    const float room = std::max(1.F, width - 2 * ImGui::GetStyle().FramePadding.x);
    const auto* end = ImGui::FindRenderedTextEnd(label.c_str());
    std::string wrapped;
    for (auto* start = label.c_str(); start < end;) {
        const auto* stop = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), start, end, room);
        if (!wrapped.empty()) wrapped += '\n';
        wrapped.append(start, stop);
        start = stop;
        while (start < end && *start == ' ') ++start;
    }
    wrapped += end; // Preserve any hidden ID suffix.
    return wrapped;
}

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
    if (beginItemPopup("##options", static_cast<bool>(drawItems))) {
        drawItems();
        ImGui::EndPopup();
    }
}

std::optional<std::size_t> breadcrumbBar(const char* id, const std::vector<std::string>& levels, float width) {
    const float available = ImGui::GetContentRegionAvail().x;
    const float room = std::floor(width > 0 ? std::min(width, available) : available);
    ScopedId scope(id);
    constexpr auto popup = "##ancestors";
    if (levels.empty() || room < 1) {
        beginItemPopup(popup, false);
        return {};
    }
    const auto t = ThemeTokens::dark();
    const float height = ImGui::GetFrameHeight();
    const float pad = std::ceil(4 * scale());
    const float separator = ImGui::CalcTextSize(">").x + 2 * pad;
    const auto extent = [&](const char* label) {
        return std::max(height, ImGui::CalcTextSize(label).x + 2 * pad);
    };
    std::vector<float> widths;
    widths.reserve(levels.size());
    float total = 0;
    for (const auto& level : levels) {
        widths.push_back(extent(level.c_str()));
        total += (widths.size() > 1 ? separator : 0) + widths.back();
    }

    // Preserve the deepest visible suffix. On very narrow strips the menu contains the entire path.
    const float more = extent("...");
    std::size_t first = 0;
    if (levels.size() > 1 && total > room) {
        first = levels.size() - 1;
        float required = more + separator + widths.back();
        if (room < more + separator + height) first = levels.size();
        while (first > 1 && required + separator + widths[first - 1] <= room) {
            --first;
            required += separator + widths[first];
        }
    }

    const auto part = [&](int index, const char* label, float w, bool current) {
        ScopedId item(index);
        const bool pressed = ImGui::InvisibleButton("##level", {w, height}, ImGuiButtonFlags_EnableNav);
        if (!ImGui::IsItemVisible()) return pressed;
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        auto* draw = ImGui::GetWindowDrawList();
        const bool hover = ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride);
        if (hover) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            draw->AddRectFilled(a, b, ImGui::GetColorU32(t.hover), ImGui::GetStyle().FrameRounding);
        }
        const auto text = ImGui::CalcTextSize(label);
        const float inset = std::max(0.F, std::min(pad, (w - 1) * .5F));
        const float x = a.x + (text.x + 2 * inset < w && index < 0 ? (w - text.x) * .5F : inset);
        ScopedStyle style;
        style.color(ImGuiCol_Text, current ? t.selectedText : t.text);
        // A filename may contain ImGui's ## marker. Render the full literal range, with an index-only ID.
        ImGui::RenderTextEllipsis(draw, {x, a.y + ImGui::GetStyle().FramePadding.y}, {b.x - inset, b.y},
                                  b.x - inset, label, label + std::strlen(label), &text);
        if (hover && index < 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            ImGui::SetTooltip("%s", caption("Show path", "顯示路徑", "显示路径"));
        else if (hover && text.x > w - 2 * inset) ImGui::SetTooltip("%s", label);
        return pressed;
    };
    std::optional<std::size_t> selected;
    ImGui::BeginGroup();
    const float right = ImGui::GetCursorScreenPos().x + room;
    if (first && part(-1, "...", std::min(room, more), false)) ImGui::OpenPopup(popup);
    for (auto i = first; i < levels.size(); ++i) {
        if (i) {
            ImGui::SameLine(0, 0);
            const auto p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddText({p.x + pad, p.y + ImGui::GetStyle().FramePadding.y},
                                                 ImGui::GetColorU32(t.muted), ">");
            ImGui::Dummy({separator, height});
            ImGui::SameLine(0, 0);
        }
        const float w = std::clamp(right - ImGui::GetCursorScreenPos().x, 1.F, widths[i]);
        if (part(static_cast<int>(i), levels[i].c_str(), w, i + 1 == levels.size())) selected = i;
    }
    ImGui::EndGroup();
    if (beginItemPopup(popup, first != 0)) {
        const auto& style = ImGui::GetStyle();
        const float limit = ImGui::GetWindowViewport()->WorkSize.x - 2 * (style.WindowPadding.x +
                            style.DisplaySafeAreaPadding.x) - style.ScrollbarSize;
        const float w = std::max(1.F, std::min(limit, *std::max_element(widths.begin(), widths.begin() + first)));
        for (std::size_t i = 0; i < first; ++i) {
            if (!part(static_cast<int>(i), levels[i].c_str(), w, i + 1 == levels.size())) continue;
            selected = i;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return selected;
}

ConflictAction conflictBanner(const char* id, const std::string& message) {
    const float width = std::floor(ImGui::GetContentRegionAvail().x);
    if (width < 1) return ConflictAction::None;
    ScopedId scope(id);
    const auto t = ThemeTokens::dark();
    const auto& style = ImGui::GetStyle();
    const auto* description = message.empty() ?
        caption("This file changed on disk. Reloading will discard unsaved edits.",
                "磁碟檔案已變更。重新載入將捨棄未儲存的編輯。",
                "磁盘文件已更改。重新加载将丢弃未保存的编辑。") : message.c_str();
    struct Choice {
        ConflictAction action;
        ButtonVariant variant;
        std::string label;
        const char* hint;
    };
    Choice choices[] = {
        {ConflictAction::ReloadFromDisk, ButtonVariant::Primary,
         caption("Reload from Disk", "從磁碟重新載入", "从磁盘重新加载"),
         caption("Discard local edits and load the disk copy.", "捨棄本機編輯並載入磁碟檔案。", "丢弃本地编辑并加载磁盘文件。")},
        {ConflictAction::OverwriteDisk, ButtonVariant::Default,
         caption("Overwrite Disk", "覆寫磁碟檔案", "覆盖磁盘文件"),
         caption("Replace the disk copy with local edits.", "以本機編輯覆寫磁碟檔案。", "用本地编辑覆盖磁盘文件。")},
        {ConflictAction::Dismiss, ButtonVariant::Toolbar, tr("Dismiss"),
         caption("Keep both copies unchanged.", "保留兩個版本。", "保留两个版本。")}
    };

    const auto start = ImGui::GetCursorScreenPos();
    const float stripe = std::min(width, std::ceil(3 * scale()));
    const float padX = std::min(std::ceil(8 * scale()), std::floor(width * .08F));
    const float padY = std::ceil(6 * scale());
    const float inner = std::max(1.F, width - stripe - 2 * padX);
    const auto gap = style.ItemSpacing;
    float rowWidth = 2 * gap.x;
    for (const auto& choice : choices) rowWidth += buttonWidth(choice.label.c_str());
    const bool stack = rowWidth > inner;
    const auto text = ImGui::CalcTextSize(description, nullptr, false, inner);
    const bool inlineActions = text.x + gap.x * 2 + rowWidth <= inner && text.y <= ImGui::GetFrameHeight();
    const float height = ImGui::GetFrameHeight();
    float actionsHeight = height;
    if (stack) {
        actionsHeight = 2 * gap.y;
        for (auto& choice : choices) {
            if (buttonWidth(choice.label.c_str()) > inner) choice.label = wrapAction(choice.label, inner);
            actionsHeight += ImGui::CalcTextSize(choice.label.c_str()).y + 2 * style.FramePadding.y;
        }
    }
    const float content = inlineActions ? height : text.y + gap.y + actionsHeight;
    const ImVec2 end{start.x + width, start.y + content + 2 * padY};

    ImGui::BeginGroup();
    ImGui::Dummy({width, end.y - start.y});
    ImGui::PushClipRect(start, end, true);
    auto* draw = ImGui::GetWindowDrawList();
    auto tint = t.warning;
    tint.w = .07F;
    draw->AddRectFilled(start, end, ImGui::GetColorU32(tint), style.FrameRounding);
    draw->AddRectFilled(start, {start.x + stripe, end.y}, ImGui::GetColorU32(t.warning));
    const float left = start.x + stripe + padX;
    const float top = start.y + padY;
    draw->AddText(nullptr, 0, {left, top + (inlineActions ? (height - text.y) * .5F : 0)},
                  ImGui::GetColorU32(t.text), description, nullptr, inner);
    ImVec2 position{inlineActions ? end.x - padX - rowWidth : left, end.y - padY - actionsHeight};
    auto result = ConflictAction::None;
    for (const auto& choice : choices) {
        const float w = stack ? inner : buttonWidth(choice.label.c_str());
        ImGui::SetCursorScreenPos(position);
        if (button(choice.label.c_str(), {choice.variant, false, false, choice.hint, {w, 0}})) result = choice.action;
        if (stack) position.y += ImGui::GetItemRectSize().y + gap.y;
        else position.x += w + gap.x;
    }
    ImGui::PopClipRect();
    ImGui::EndGroup();
    return result;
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
    const auto labelFor = [](const std::string& label, float room) {
        return buttonWidth(label.c_str()) > room ? wrapAction(label, room) : label;
    };
    const auto actionHeight = [&](const std::string& label) {
        return std::max(22 * dpi, ImGui::CalcTextSize(label.c_str(), nullptr, true).y + 2 * style.FramePadding.y);
    };
    auto primary = labelFor(spec.primary, inner);
    auto alternate = labelFor(spec.secondary, inner);
    const float content = title.y + (described ? 6 * dpi + description.y : 0) + 10 * dpi +
                          actionHeight(primary) + (stack ? actionHeight(alternate) + style.ItemSpacing.y : 0.F);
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
        if (space < inner) { // A vertical scrollbar can narrow the child after layout.
            primary = labelFor(spec.primary, space);
            alternate = labelFor(spec.secondary, space);
        }
        const auto size = [&](float w, const std::string& label) {
            return ImVec2{vertical ? space : std::min(space, w), actionHeight(label)};
        };
        if (button(primary.c_str(), {ButtonVariant::Primary, false, spec.primaryDisabled,
                                     spec.primaryTooltip, size(primaryWidth, primary)}))
            action = EmptyStateAction::Primary;
        if (secondary) {
            if (!vertical) ImGui::SameLine();
            ScopedId second(1);
            if (button(alternate.c_str(), {ButtonVariant::Default, false, spec.secondaryDisabled,
                                           spec.secondaryTooltip, size(secondaryWidth, alternate)}))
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
    const auto asset = std::string(caption("Asset: ", "資產: ", "资产: ")) + (spec.dirty ? "* " : "") + spec.asset;
    const auto* object = spec.boundTo.empty() ? caption("Unbound", "未綁定", "未绑定") : spec.boundTo.c_str();
    const auto binding = std::string(caption("Bound to: ", "綁定至: ", "绑定至: ")) + object;
    const char* ping = caption("Ping", "定位", "定位");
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
    // Short strips should show the file and object names before their descriptive prefixes.
    std::string filename;
    if (!spec.asset.empty() && ImGui::CalcTextSize(asset.c_str()).x > width) {
        const auto slash = spec.asset.find_last_of("/\\");
        filename = (spec.dirty ? "* " : "") + spec.asset.substr(slash == std::string::npos ? 0 : slash + 1);
    }
    const auto& label = filename.empty() ? asset : filename;
    draw->PushClipRect(row.Min, {right, row.Max.y}, true);
    ImGui::RenderTextEllipsis(draw, {row.Min.x, textY}, {right, row.Max.y}, right, label.data(),
                             label.data() + label.size(), nullptr);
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
        if (ImGui::Button("###binding", {chipWidth, height})) action = AssetBindingAction::SelectObject;
        const float inset = std::min(style.FramePadding.x, std::floor(chipWidth * .08F));
        const auto* text = ImGui::CalcTextSize(binding.c_str()).x + 2 * inset <= chipWidth ? binding.c_str() : object;
        const auto size = ImGui::CalcTextSize(text);
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const float left = a.x + std::max(inset, std::floor((chipWidth - size.x) * .5F));
        ImGui::RenderTextEllipsis(draw, {left, textY}, {b.x - inset, b.y}, b.x - inset, text, text + std::strlen(text), &size);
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
    ImGui::TextUnformatted(caption("Create Node...", "建立節點...", "创建节点..."));
    // Keep the search field and the actions below the list visible on small, high-DPI displays.
    const auto& style = ImGui::GetStyle();
    const auto* viewport = ImGui::GetWindowViewport();
    const auto work = viewport->WorkSize;
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float font = ImGui::GetFontSize();
    const float maxWidth = work.x - 2 * (style.WindowPadding.x + style.DisplaySafeAreaPadding.x) - style.ScrollbarSize;
    const float maxHeight = work.y - 2 * (style.WindowPadding.y + style.DisplaySafeAreaPadding.y) -
                            2 * (ImGui::GetFrameHeight() + style.ItemSpacing.y) - line;
    // Leave the wire visible when a readable list will fit beside the anchor.
    const float anchor = ImGui::GetMousePosOnOpeningCurrentPopup().x - viewport->WorkPos.x;
    const bool left = ImGui::GetCurrentWindow()->AutoPosLastDirection == ImGuiDir_Left;
    const float beside = (left ? anchor : work.x - anchor) - style.DisplaySafeAreaPadding.x - 2 * style.WindowPadding.x - 2;
    const float limit = beside >= 9 * font ? std::min(maxWidth, beside) : maxWidth;
    const float width = std::max(1.F, std::min(21 * font, limit));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(width);
    bool changed;
    {
        ScopedStyle field;
        field.color(ImGuiCol_NavCursor, {0, 0, 0, 0}); // The search field already draws its own focus outline.
        changed = inputText("##search", searchFilter);
    }
    const bool accept = ImGui::IsItemFocused() &&
        (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false));
    const auto matches = [&](const std::string& text) {
        return std::search(text.begin(), text.end(), searchFilter.begin(), searchFilter.end(),
            [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) != text.end();
    };
    // A popup chooses its position on the first measured frame. Give the list an
    // explicit height from that frame onward, including space for group headings.
    std::map<std::string, std::vector<const NodeCreateEntry*>> groups;
    float listHeight = 0;
    for (const auto& entry : entries) {
        if (!searchFilter.empty() && !matches(entry.label) && !matches(entry.category) && !matches(entry.id)) continue;
        auto& items = groups[entry.category];
        if (items.empty() && !entry.category.empty()) listHeight += line + 2 * style.SeparatorTextPadding.y;
        items.push_back(&entry);
        listHeight += line;
    }

    std::optional<std::string> selected;
    if (accept && !groups.empty()) selected = groups.begin()->second.front()->id;
    if (ImGui::IsWindowAppearing() && !searchFilter.empty()) listHeight = maxHeight;
    else listHeight -= style.ItemSpacing.y;
    listHeight = std::clamp(std::min(listHeight, maxHeight), line, 10 * line);
    if (ImGui::BeginChild("##entries", {width, listHeight})) {
        if (changed || ImGui::IsWindowAppearing()) ImGui::SetScrollY(0);
        if (groups.empty()) ImGui::TextDisabled("%s", caption("No matching nodes", "沒有符合的節點", "没有匹配的节点"));
        for (const auto& [category, items] : groups) {
            if (!category.empty()) ImGui::SeparatorText(category.c_str());
            for (const auto* entry : items) {
                ScopedId item(entry->id.c_str());
                if (ImGui::Selectable(entry->label.c_str())) selected = entry->id;
                if (ImGui::IsItemHovered() && ImGui::CalcTextSize(entry->label.c_str()).x > ImGui::GetContentRegionAvail().x)
                    ImGui::SetTooltip("%s", entry->label.c_str());
            }
        }
    }
    ImGui::EndChild();
    if (selected) ImGui::CloseCurrentPopup();
    return selected;
}
}
