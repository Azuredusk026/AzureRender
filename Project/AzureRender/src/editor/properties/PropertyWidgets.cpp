#include "PropertyWidgets.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace azurerender::ui {
namespace {
void sampleEdit(PropertyEditEvent& result) {
    result.began |= ImGui::IsItemActivated();
    result.ended |= ImGui::IsItemDeactivatedAfterEdit();
    // Losing window focus clears mouse state, which also deactivates a drag.
    const bool interrupted = ImGui::GetIO().AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if (interrupted && (ImGui::IsItemActive() || ImGui::IsItemDeactivated())) {
        result.cancelled = true;
        ImGui::ClearActiveID();
    }
}

void directionEditor(PropertyEditEvent& result, float gap) {
    constexpr float radians = .01745329252F;
    const auto v = result.value.get<std::array<float, 3>>();
    float elevation = std::asin(std::clamp(v[1], -1.F, 1.F)) / radians;
    float azimuth = std::atan2(v[2], v[0]) / radians;
    const float width = std::max(1.F, std::floor((ImGui::GetContentRegionAvail().x - gap) * .5F));
    const auto slider = [&](const char* id, float& value, float limit, const char* hint) {
        ImGui::SetNextItemWidth(width);
        FieldFrame frame;
        result.changed |= ImGui::SliderFloat(id, &value, -limit, limit, "%.1f°");
        sampleEdit(result);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr(hint));
    };
    ImGui::BeginGroup();
    slider("##elevation", elevation, 90, "仰角");
    ImGui::SameLine(0, gap);
    slider("##azimuth", azimuth, 180, "方位角");
    ImGui::EndGroup();
    if (result.changed) {
        const float horizontal = std::cos(elevation * radians);
        result.value = {horizontal * std::cos(azimuth * radians), std::sin(elevation * radians),
                        horizontal * std::sin(azimuth * radians)};
    }
}

constexpr const char* axes[] = {"X", "Y", "Z"};
constexpr float minNumberScale = .76F;

void axisText(char (&text)[64], float value, unsigned precision, float room) {
    for (int digits = static_cast<int>(std::min(precision, 9U)); ; --digits) {
        std::snprintf(text, sizeof(text), "%.*f", digits, value);
        if (digits) {
            // Align whole numbers at one decimal without padding the row with zeros.
            char* end = text + std::strlen(text);
            while (end > text + 1 && end[-1] == '0' && end[-2] != '.') *--end = 0;
        }
        if (!digits || ImGui::CalcTextSize(text).x * minNumberScale <= room) break;
        if (value != 0 && std::abs(value) < std::pow(10.F, 1 - digits)) break;
    }
    // Never display a truncated integer or exponent as a different magnitude.
    if (ImGui::CalcTextSize(text).x * minNumberScale > room || (value != 0 && !std::strpbrk(text, "123456789"))) {
        std::snprintf(text, sizeof(text), "%.0e", value);
        if (auto* exponent = std::strchr(text, 'e')) {
            const int power = std::atoi(exponent + 1);
            std::snprintf(exponent + 1, sizeof(text) - (exponent + 1 - text), "%d", power);
        }
        if (ImGui::CalcTextSize(text).x * minNumberScale > room) std::snprintf(text, sizeof(text), "…");
    }
}

// Fit the display only. The active text editor and the edit operation keep the original value.
void drawAxis(int axis, float value, unsigned precision, bool mixed, bool editing, const UiMetrics& metrics) {
    if (!ImGui::IsItemVisible()) return;
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const auto t = ThemeTokens::dark();
    const float dpi = metrics.scale;
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(a, b, true);
    const float stripe = a.x + 1.F + metrics.axisStripe * .5F;
    draw->AddLine({stripe, a.y + 3*dpi}, {stripe, b.y - 3*dpi},
                  ImGui::GetColorU32(ThemeTokens::axis(axis)), metrics.axisStripe);
    if (!editing) {
        const auto* letter = axes[axis];
        const bool compact = b.x - a.x < 38 * dpi;
        const float space = std::min(dpi, ImGui::GetFontSize() / 14.F);
        const float letterSize = ImGui::GetFontSize() * (compact ? .85F : 1.F);
        const float y = std::floor((a.y + b.y - letterSize) * .5F);
        const float x = std::ceil(stripe + metrics.axisStripe * .5F + (compact ? 1 : 2)*space);
        draw->AddText(ImGui::GetFont(), letterSize, {x, y}, ImGui::GetColorU32(t.muted), letter);
        const float numberX = x + std::ceil(ImGui::GetFont()->CalcTextSizeA(letterSize, FLT_MAX, 0, letter).x)
                                + (compact ? 1 : 3)*space;
        const float room = std::max(1.F, b.x - numberX - (compact ? 2 : 3)*space);
        char text[64] = "—";
        if (!mixed) axisText(text, value, precision, room);
        const float width = ImGui::CalcTextSize(text).x;
        const float size = ImGui::GetFontSize() * std::clamp(room / width, minNumberScale, 1.F);
        draw->PushClipRect({numberX, a.y}, b, true);
        draw->AddText(ImGui::GetFont(), size,
            {std::floor(numberX + std::max(0.F, (room - width) * .5F)), std::floor((a.y + b.y - size) * .5F)},
            ImGui::GetColorU32(mixed ? t.muted : t.text), text);
        draw->PopClipRect();
    }
    draw->PopClipRect();
}

void vectorEditor(PropertyEditEvent& result, const reflection::Property& field, const nlohmann::json& state,
                  const nlohmann::json& defaults, const UiMetrics& metrics,
                  const std::function<void(const std::string&)>& observe) {
    auto values = result.value.get<std::array<float, 3>>();
    const float gap = std::round(metrics.axisSpacing);
    const float width = std::max(1.F, std::floor((ImGui::GetContentRegionAvail().x - 2 * gap) / 3));
    ImGui::BeginGroup();
    for (int axis = 0; axis < 3; ++axis) {
        if (axis) ImGui::SameLine(0, gap);
        ScopedId id(axis);
        const auto suffix = field.name + "." + std::to_string(axis);
        const bool mixed = state.at("mixedAxes").at(axis).get<bool>();
        const auto item = ImGui::GetID("##value");
        const bool typing = ImGui::TempInputIsActive(item);
        ImGui::SetNextItemWidth(width);
        {
            // A single native drag covers the stripe, letter and value. Its built-in
            // text mode takes the full slot, including on a plain click-release.
            auto padding = ImGui::GetStyle().FramePadding;
            padding.x = std::min(padding.x, std::max(metrics.axisStripe + 2, width * .1F));
            ScopedStyle style;
            style.variable(ImGuiStyleVar_FramePadding, padding)
                 .color(ImGuiCol_NavCursor, {0, 0, 0, 0}); // FieldFrame supplies the focus ring.
            FieldFrame frame;
            if (ImGui::DragFloat("##value", &values[axis], .01F, static_cast<float>(field.minimum),
                                 static_cast<float>(field.maximum), "", ImGuiSliderFlags_NoRoundToFormat)) {
                result.changed = true;
                result.axis = axis;
                result.value = values[axis];
            }
            drawAxis(axis, values[axis], field.precision, mixed, typing || ImGui::TempInputIsActive(item), metrics);
        }
        observe("axis.value." + suffix);
        sampleEdit(result);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && !ImGui::IsItemActive()) {
            if (mixed) ImGui::SetTooltip("%s · %s", axes[axis], tr("多个值"));
            else ImGui::SetTooltip("%s · %s  %.7g %s", tr(field.label.c_str()), axes[axis], values[axis], field.unit.c_str());
        }
        if (ImGui::BeginPopupContextItem("##axis-actions")) {
            const std::string reset = std::string(tr("Reset")) + " ";
            if (ImGui::MenuItem((reset + axes[axis]).c_str())) {
                result.changed = result.ended = true;
                result.axis = axis;
                result.value = defaults.at(axis);
            }
            observe("axis.reset." + suffix);
            if (ImGui::MenuItem((reset + tr("All")).c_str())) {
                result.changed = result.ended = true;
                result.axis.reset();
                result.value = defaults;
            }
            observe("field.reset." + field.name);
            ImGui::EndPopup();
        }
    }
    ImGui::EndGroup();
}
} // namespace

PropertyEditEvent propertyEditor(const reflection::Property& field, const nlohmann::json& state,
                                  const nlohmann::json& defaults, float scale,
                                  const std::function<void(const std::string&)>& observe) {
    PropertyEditEvent result;
    result.value = state.at("value");
    const auto metrics = UiMetrics::fromScale(scale);
    const bool mixed = state.at("mixed").get<bool>();
    propertyLabel(tr(field.label.c_str()), metrics, field.unit.c_str(), mixed);
    if (field.directionAngles) {
        directionEditor(result, metrics.axisSpacing);
        return result;
    }
    if (field.kind == reflection::Kind::Vector3) {
        vectorEditor(result, field, state, defaults, metrics, observe);
        return result;
    }

    if (result.value.is_boolean()) {
        bool value = result.value.get<bool>();
        result.changed = checkbox("##value", &value, mixed);
        result.value = value;
    } else if (result.value.is_number_unsigned()) {
        auto value = result.value.get<std::uint64_t>();
        const auto low = static_cast<std::uint64_t>(std::max(0., field.minimum));
        const auto high = static_cast<std::uint64_t>(field.maximum);
        FieldFrame frame;
        result.changed = ImGui::DragScalar("##value", ImGuiDataType_U64, &value, 1, &low, &high, mixed ? "---" : nullptr);
        result.value = value;
    } else if (result.value.is_number_integer()) {
        auto value = result.value.get<std::int64_t>();
        const auto low = static_cast<std::int64_t>(field.minimum);
        const auto high = static_cast<std::int64_t>(field.maximum);
        FieldFrame frame;
        result.changed = ImGui::DragScalar("##value", ImGuiDataType_S64, &value, 1, &low, &high, mixed ? "---" : nullptr);
        result.value = value;
    } else if (result.value.is_number()) {
        float value = result.value.get<float>();
        const auto format = "%." + std::to_string(field.precision) + "f";
        FieldFrame frame;
        result.changed = ImGui::DragFloat("##value", &value, .01F, static_cast<float>(field.minimum),
                                          static_cast<float>(field.maximum), mixed ? "---" : format.c_str());
        result.value = value;
    } else if (result.value.is_string()) {
        auto value = result.value.get<std::string>();
        result.changed = inputText("##value", value, ImGuiInputTextFlags_EnterReturnsTrue);
        result.value = value;
    }
    sampleEdit(result);
    return result;
}
} // namespace azurerender::ui
