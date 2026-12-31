#pragma once
#include "editor/console/ConsoleLogModel.hpp"
#include "ui/Icons.hpp"
#include "ui/localization/Localization.hpp"
#include <cmath>
#include <string>

namespace azurerender::studio {
// Snapshot the same bounded stream as the console. Pausing or filtering its view
// does not affect the last message or the two counters in the window chrome.
struct LogSummary {
    DiagnosticLevel level = DiagnosticLevel::Info;
    std::string text;
    unsigned errors = 0, warnings = 0;

    static LogSummary from(const std::vector<std::string>& lines) {
        LogSummary summary;
        for (const auto& line : lines) {
            summary.level = consoleMessageLevel(line);
            summary.errors += summary.level == DiagnosticLevel::Error;
            summary.warnings += summary.level == DiagnosticLevel::Warning;
        }
        if (!lines.empty()) {
            const auto& line = lines.back();
            const auto code = line.find("][code=");
            const auto end = code == std::string::npos ? code : line.find("] ", code);
            summary.text = end == std::string::npos ? line : line.substr(end + 2);
            for (auto& c : summary.text) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        }
        return summary;
    }
    static LogSummary current() {
        LogSummary result;
        RuntimeDiagnostics::instance().visitMessages([&](const auto& lines) { result = from(lines); });
        return result;
    }
};

inline bool logButton(const LogSummary& log, ImVec2 size, float dpi) {
    const auto theme = ui::ThemeTokens::dark();
    const auto p = ImGui::GetWindowPos();
    ImGui::SetCursorScreenPos(p);
    ImGui::PushStyleColor(ImGuiCol_Button, theme.recessed);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.F);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.F);
    const bool pressed = ImGui::Button("##console-link", size);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    const auto iconSize = 14.F * dpi;
    const float center = p.y + size.y * .5F;
    const float iconY = center - iconSize * .5F;
    const float baseline = std::floor(center - ImGui::GetFontSize() * .5F);
    const auto levelIcon = log.level == DiagnosticLevel::Error ? ui::Icon::Error :
        log.level == DiagnosticLevel::Warning ? ui::Icon::Warning : ui::Icon::Info;
    const auto levelColor = log.level == DiagnosticLevel::Error ? theme.error :
        log.level == DiagnosticLevel::Warning ? theme.warning : theme.accent;
    auto* list = ImGui::GetWindowDrawList();
    auto right = p.x + size.x - 8.F*dpi;
    const auto badge = [&](ui::Icon icon, unsigned count, ImVec4 color) {
        const auto value = std::to_string(count);
        const auto width = ImGui::CalcTextSize(value.c_str()).x + iconSize + 16.F*dpi;
        list->AddRectFilled({right - width, p.y + 2*dpi}, {right, p.y + size.y - 2*dpi},
                            ImGui::GetColorU32(theme.control), 4*dpi);
        const auto tint = ImGui::GetColorU32(count ? color : theme.muted);
        ui::drawIcon(icon, {right - width + 5.F*dpi, iconY}, iconSize, tint);
        list->AddText({right - width + iconSize + 10.F*dpi, baseline}, tint, value.c_str());
        right -= width + 5.F*dpi;
    };
    badge(ui::Icon::Warning, log.warnings, theme.warning);
    badge(ui::Icon::Error, log.errors, theme.error);
    ui::drawIcon(levelIcon, {p.x + 9.F*dpi, iconY}, iconSize, ImGui::GetColorU32(levelColor));
    const char* message = log.text.empty() ? ui::tr("就绪") : log.text.c_str();
    const ImVec2 start{p.x + 30.F*dpi, baseline};
    if (right > start.x) {
        const float ellipsis = ImGui::CalcTextSize("…").x;
        const char* end = nullptr;
        auto* font = ImGui::GetFont();
        const auto width = right - start.x - 6.F*dpi;
        if (width > ellipsis) {
            font->CalcTextSizeA(ImGui::GetFontSize(), width - ellipsis, 0, message, nullptr, &end);
            list->AddText(start, ImGui::GetColorU32(theme.text), message, end);
            if (end && *end)
                list->AddText({start.x + width - ellipsis, baseline}, ImGui::GetColorU32(theme.muted), "…");
        }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(480.F*dpi);
        ImGui::TextUnformatted(message);
        ImGui::TextDisabled(ui::tr("打开控制台 · %u 个错误 · %u 个警告"), log.errors, log.warnings);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    return pressed;
}
} // namespace azurerender::studio
