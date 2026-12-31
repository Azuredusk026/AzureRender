#pragma once
#ifdef AZURERENDER_HAS_IMGUI
#include "StoryCommandWidgets.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <string>

namespace azurerender::story {
// Each variable can have one condition and one mutation per branch. Keep the
// scalar form for == and assignment compatible with the director's v1 data.
template <typename Observe>
void editExpressions(const EditorContext& context,nlohmann::json& row, const nlohmann::json& variables,
                     bool condition, float dpi, const char* prefix, Observe observe,
                     const std::string& search={}) {
    using Json = nlohmann::json;
    const bool zh = ui::language()==ui::Language::Chinese;
    const auto* field = condition ? "when" : "set";
    ImGui::PushID(field);
    if (variables.empty()) ImGui::TextDisabled("%s", zh ? "先在写作面板声明变量。" : "Declare a variable in Writing.");
    for (const auto& [name, value] : variables.items()) {
        if (!search.empty() && name.find(search)==std::string::npos) continue;
        ImGui::PushID(name.c_str());
        const auto widget = std::string(prefix) + field + "." + name;
        bool enabled = row.contains(field) && row.at(field).contains(name);
        if (ImGui::Checkbox(name.c_str(), &enabled)) {
            if (enabled) row[field][name] = value;
            else {
                row[field].erase(name);
                if (row[field].empty()) row.erase(field);
            }
        }
        observe(widget);
        if (enabled) {
            ui::nextToolbarItem(158*dpi);
            auto& term = row[field][name];
            Json operand = term.is_object() ? term.at("value") : term;
            const std::string scalar = condition ? "==" : "=";
            auto op = term.is_object() ? term.at("op").get<std::string>() : scalar;
            ImGui::SetNextItemWidth(68*dpi);
            if (ImGui::BeginCombo("##op", op.c_str())) {
                const auto choose = [&](const char* symbol, const char* action) {
                    if (ImGui::Selectable(symbol, op == symbol)) op = symbol;
                    observe(widget + ".op." + action);
                };
                choose(scalar.c_str(), "equals");
                if (condition) {
                    choose("!=", "ne");
                    if (operand.is_number()) {
                        choose(">=", "ge");
                        choose(">", "gt");
                        choose("<=", "le");
                        choose("<", "lt");
                    }
                } else if (operand.is_number()) {
                    choose("+=", "add");
                    choose("-=", "subtract");
                }
                ImGui::EndCombo();
            }
            observe(widget + ".op");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(std::max(60*dpi, ImGui::GetContentRegionAvail().x - 3*dpi));
            if (operand.is_boolean()) {
                auto b = operand.get<bool>();
                if (ImGui::Checkbox(zh ? (b ? "真###bool" : "假###bool") : (b ? "True###bool" : "False###bool"), &b)) operand = b;
            } else if (operand.is_number()) {
                auto x = operand.get<double>();
                if (ImGui::InputDouble("##amount", &x, 0, 0, "%.17g") && std::isfinite(x)) operand = x;
            } else {
                auto& text=operand.get_ref<std::string&>();
                if (!resourceChoice(context,name,value.get_ref<const std::string&>(),text,
                                    [&](const auto& option){observe(widget+".value."+option);}))
                    ui::inputText("##value",text);
            }
            observe(widget + ".value");
            if (op != scalar || (condition && term.is_object())) term = {{"op", op}, {"value", operand}};
            else term = operand;
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}
} // namespace azurerender::story
#endif
