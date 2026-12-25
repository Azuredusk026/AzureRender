#include "TelemetryPlots.hpp"

#include "ThemeTokens.hpp"
#include "UiMetrics.hpp"
#include "UiScopes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace azurerender::ui {
namespace {

bool measured(float value) { return std::isfinite(value) && value >= 0; }

// Reserve space for the duration even in a narrow dock. Long names stay in the tooltip.
void caption(const char* label, float value, float width, ImVec4 color) {
    const auto origin = ImGui::GetCursorScreenPos();
    const float height = ImGui::GetTextLineHeight();
    char number[64] = "--";
    if (measured(value)) std::snprintf(number, sizeof(number), "%.2f ms", value);
    const float right = origin.x + width;
    const float x = std::max(origin.x, right - ImGui::CalcTextSize(number).x);
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, {right, origin.y + height}, true);
    draw->AddText({x, origin.y}, ImGui::GetColorU32(color), number);
    draw->PopClipRect();
    const float end = x - ImGui::GetStyle().ItemInnerSpacing.x;
    if (end > origin.x) {
        draw->PushClipRect(origin, {end, origin.y + height}, true);
        draw->AddText(origin, ImGui::GetColorU32(ImGuiCol_Text), label);
        draw->PopClipRect();
    }
    ImGui::Dummy({width, height});
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s    %s", label, number);
}

} // namespace

void telemetryPlot(const char* label, const std::vector<float>& values, GraphTone tone, float height) {
    const auto theme = ThemeTokens::dark();
    const auto metrics = UiMetrics::fromScale(std::clamp(ImGui::GetStyle().FontScaleDpi, .75F, 3.F));
    const float width = std::max(1.F, ImGui::GetContentRegionAvail().x);
    const ImVec2 size{width, height > 0 && std::isfinite(height) ? height : 1.6F * metrics.controlHeight};
    const auto color = graphColor(tone);
    ScopedId id(label);
    caption(label, values.empty() ? -1.F : values.back(), width, color);
    ScopedStyle style;
    style.color(ImGuiCol_PlotLines, color).color(ImGuiCol_PlotLinesHovered, theme.text)
         .color(ImGuiCol_FrameBg, theme.recessed).variable(ImGuiStyleVar_FramePadding, ImVec2{3, 3});

    float peak = .001F;
    bool gaps = false;
    for (const float sample : values) {
        if (measured(sample)) peak = std::max(peak, sample);
        else gaps = true;
    }
    if (peak < (std::numeric_limits<float>::max)() / 2.F) peak *= 1.1F;
    const bool visible = size.x > 6.F && size.y > 6.F;
    const int count = visible && !gaps ? static_cast<int>(values.size()) : 0;
    ImGui::PlotLines("##trend", values.data(), count, 0, nullptr, 0, peak, size);
    if (!visible || values.empty() || !ImGui::IsItemVisible() || (!gaps && count > 1)) return;

    // Never pass missing timestamps to PlotLines or connect across a gap.
    const auto origin = ImGui::GetItemRectMin();
    auto* draw = ImGui::GetWindowDrawList();
    const auto ink = ImGui::GetColorU32(color);
    const float step = (size.x - 6) / static_cast<float>(std::max<std::size_t>(1, values.size() - 1));
    ImVec2 previous;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (!measured(values[i])) continue;
        const ImVec2 point{origin.x + 3 + step * static_cast<float>(i),
                           origin.y + 3 + (1.F - values[i] / peak) * (size.y - 6)};
        if (i && measured(values[i - 1])) draw->AddLine(previous, point, ink);
        else draw->AddCircleFilled(point, 1.5F, ink);
        previous = point;
    }
    if (ImGui::IsItemHovered()) {
        const float index = std::round((ImGui::GetIO().MousePos.x - origin.x - 3) / step);
        const auto i = static_cast<std::size_t>(std::clamp(index, 0.F, static_cast<float>(values.size() - 1)));
        if (measured(values[i])) ImGui::SetTooltip("%zu    %.3f ms", i, values[i]);
        else ImGui::SetTooltip("%zu    No sample", i);
    }
}

void telemetryBar(const char* label, float value, float total, GraphTone tone) {
    const float width = std::max(1.F, ImGui::GetContentRegionAvail().x);
    const auto color = graphColor(tone);
    caption(label, value, width, color);
    const ImVec2 size{width, std::max(3.F, .3F * ImGui::GetTextLineHeight())};
    const auto origin = ImGui::GetCursorScreenPos();
    auto* draw = ImGui::GetWindowDrawList();
    const auto track = [&](float fraction, ImVec4 fill) {
        draw->AddRectFilled(origin, {origin.x + fraction * width, origin.y + size.y},
                            ImGui::GetColorU32(fill), size.y * .5F);
    };
    track(1, ThemeTokens::dark().control);
    const bool valid = measured(value) && measured(total) && total > 0;
    if (valid && value > 0) track(std::min(1.F, value / total), color);
    ImGui::Dummy(size);
    if (valid && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s    %.3f ms / %.3f ms (%.1f%%)", label, value, total, 100.0 * value / total);
}

} // namespace azurerender::ui
