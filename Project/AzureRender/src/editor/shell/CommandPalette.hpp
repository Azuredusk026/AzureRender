#pragma once
#include "CommandSearch.hpp"
#include "ui/Widgets.hpp"
#include <imgui.h>
#include <array>
#include <functional>
#include <optional>

namespace azurerender {

// Window-local presentation state. Entries carry stable identities, never
// pointers to nodes, database records or plugin panels.
class CommandPalette {
public:
    using Populate = std::function<void(CommandSearch&)>;
    using Observer = std::function<void(const std::string&)>;

    void requestOpen() { requested_ = true; }

    std::optional<PaletteItem> draw(float dpi, const std::string& document, const Populate& populate,
                                    const Observer& observe) {
        const char* title = ui::tr("命令面板###command-palette");
        if (requested_) {
            requested_ = false;
            document_ = document;
            query_.fill(0);
            search_.clear();
            populate(search_);
            search_.filter({});
            cursor_ = 0;
            ImGui::OpenPopup(title);
        }
        if (!ImGui::IsPopupOpen(title)) return {};

        const auto* viewport = ImGui::GetMainViewport();
        const auto extent = viewport->WorkSize;
        // Keep the query at a fixed height as results shrink beneath it.
        const float maxHeight = std::min(440.F * dpi, extent.y * .84F);
        const auto& style = ImGui::GetStyle();
        const float chrome = style.WindowPadding.y * 2 + ImGui::GetFrameHeight() * 2 +
                             ImGui::GetTextLineHeight() + style.ItemSpacing.y * 5 + 2;
        const auto rows = search_.size() ? std::min<std::size_t>(search_.size(), 10) : 2;
        const float height = chrome + static_cast<float>(rows) * (rowHeight(dpi) + style.ItemSpacing.y);
        const ImVec2 size{std::min(660.F * dpi, extent.x * .92F), std::min(maxHeight, height)};
        ImGui::SetNextWindowPos({viewport->GetWorkCenter().x, viewport->WorkPos.y + (extent.y - maxHeight) * .32F},
                                ImGuiCond_Always, {.5F, 0});
        ImGui::SetNextWindowSize(size);
        bool open = true;
        if (!ImGui::BeginPopupModal(title, &open, ImGuiWindowFlags_NoSavedSettings |
                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking)) {
            search_.clear();
            return {};
        }
        const bool close = document != document_ || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        bool reveal = ImGui::IsWindowAppearing();
        if (reveal) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        if (ImGui::InputTextWithHint("##query", ui::tr("搜索命令、面板、场景对象或资源"), query_.data(), query_.size())) {
            search_.filter(query_.data());
            cursor_ = 0;
            reveal = true;
        }
        observe("palette.search");
        const int count = static_cast<int>(search_.size());
        if (count && (ImGui::IsKeyPressed(ImGuiKey_UpArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow))) {
            cursor_ = (cursor_ + (ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? count - 1 : 1)) % count;
            reveal = true;
        }
        ImGui::Separator();
        const auto footer = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
        bool clicked = false;
        if (ImGui::BeginChild("##results", {0, -footer}, ImGuiChildFlags_None, ImGuiWindowFlags_NoNavInputs)) {
            if (!count) ui::emptyState(ui::tr("没有匹配项"), ui::tr("试试更短的中文、英文或标识。"));
            ImGuiListClipper clipper;
            clipper.Begin(count);
            if (reveal && count) clipper.IncludeItemByIndex(cursor_);
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const auto& item = search_.at(i);
                    ImGui::PushID(i);
                    if (row(item, i == cursor_, dpi, observe)) {
                        cursor_ = i;
                        clicked = true;
                    }
                    if (reveal && i == cursor_) ImGui::SetScrollHereY(.5F);
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
        std::optional<PaletteItem> result;
        if (count && !search_.at(cursor_).disabled.empty()) {
            ui::statusText(search_.at(cursor_).disabled.c_str(), ui::StatusKind::Warning);
        } else {
            ImGui::TextDisabled("%s", ui::tr("↑ ↓ 选择    Enter 执行    Esc 关闭"));
            if (count && !close && (enter || clicked)) result = search_.at(cursor_);
        }
        if (close || result) {
            ImGui::CloseCurrentPopup();
            search_.clear();
        }
        ImGui::EndPopup();
        return result;
    }

private:
    CommandSearch search_;
    std::array<char, 512> query_{};
    std::string document_;
    int cursor_ = 0;
    bool requested_ = false;

    static float rowHeight(float dpi) { return std::max(31.F * dpi, ImGui::GetTextLineHeight() + 6.F); }

    static bool row(const PaletteItem& item, bool selected, float dpi, const Observer& observe) {
        static constexpr const char* categories[]{"命令", "面板", "对象", "资源"};
        static constexpr const char* keys[]{"command", "panel", "node", "asset"};
        const auto kind = static_cast<unsigned>(item.kind);
        const bool disabled = !item.disabled.empty();
        ImGui::BeginDisabled(disabled);
        const bool clicked = ImGui::Selectable("##entry", selected, ImGuiSelectableFlags_NoAutoClosePopups,
                                               {0, rowHeight(dpi)});
        observe(std::string("palette.") + keys[kind] + "." + item.id);
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const auto y = (a.y + b.y - ImGui::GetTextLineHeight()) * .5F;
        const auto left = a.x + 10.F * dpi;
        const auto start = left + 80.F * dpi;
        const auto end = b.x - 10.F * dpi;
        const auto detail = std::max(start + (end - start) * .50F, end - ImGui::CalcTextSize(item.detail.c_str()).x);
        auto* draw = ImGui::GetWindowDrawList();
        const auto text = [&](float x, float limit, const char* value, ImGuiCol color) {
            if (limit <= x) return;
            draw->PushClipRect({x, a.y}, {limit, b.y}, true);
            draw->AddText({x, y}, ImGui::GetColorU32(color), value);
            draw->PopClipRect();
        };
        text(left, start, ui::tr(categories[kind]), selected ? ImGuiCol_Text : ImGuiCol_TextDisabled);
        text(start, detail - 8.F * dpi, item.title.c_str(), ImGuiCol_Text);
        text(detail, end, item.detail.c_str(), ImGuiCol_TextDisabled);
        if (!ui::disabledHint(disabled, item.disabled.c_str()) && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s\n%s", item.title.c_str(),
                item.kind == PaletteKind::Asset ? item.detail.c_str() : item.id.c_str());
        ImGui::EndDisabled();
        return clicked;
    }
};
}
