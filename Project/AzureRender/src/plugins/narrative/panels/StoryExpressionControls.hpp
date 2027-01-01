#pragma once
#ifdef AZURERENDER_HAS_IMGUI
#include "StoryCommandWidgets.hpp"
#include "StoryControls.hpp"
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
    const auto* field = condition ? "when" : "set";
    ui::ScopedId scope(field);
    if (variables.empty()) ImGui::TextDisabled("%s", label("Declare a variable in Story Graph.","請先在故事圖中宣告變數。"));
    PropertyTable fields("story.expressions");
    for (const auto& [name, value] : variables.items()) {
        if (!search.empty() && name.find(search)==std::string::npos) continue;
        fields.row(name.c_str(),[&] {
            const auto widget = std::string(prefix) + field + "." + name;
            bool enabled = row.contains(field) && row.at(field).contains(name);
            if (ImGui::Checkbox("##enabled", &enabled)) {
                if (enabled) row[field][name] = value;
                else {
                    row[field].erase(name);
                    if (row[field].empty()) row.erase(field);
                }
            }
            observe(widget);
            hint(condition ? label("Check this variable before showing the choice.","在顯示選項前檢查這個變數。") :
                             label("Update this variable when selected.","選取後更新這個變數。"));
            if (enabled) {
                if (ImGui::GetContentRegionAvail().x>=170*dpi) ImGui::SameLine();
                auto& term = row[field][name];
                Json operand = term.is_object() ? term.at("value") : term;
                const std::string scalar = condition ? "==" : "=";
                auto op = term.is_object() ? term.at("op").get<std::string>() : scalar;
                ImGui::SetNextItemWidth(68*dpi);
                if (ImGui::BeginCombo("##op", op.c_str())) {
                    const auto choose = [&](const char* symbol, const char* action,const char* meaning) {
                        if (ImGui::Selectable(symbol, op == symbol)) op = symbol;
                        observe(widget + ".op." + action);
                        hint(meaning);
                    };
                    choose(scalar.c_str(), "equals",condition ? label("Equal to","等於") : label("Set value","設定數值"));
                    if (condition) {
                        choose("!=", "ne",label("Not equal to","不等於"));
                        if (operand.is_number()) {
                            choose(">=", "ge",label("At least","大於或等於"));
                            choose(">", "gt",label("Greater than","大於"));
                            choose("<=", "le",label("At most","小於或等於"));
                            choose("<", "lt",label("Less than","小於"));
                        }
                    } else if (operand.is_number()) {
                        choose("+=", "add",label("Add to value","累加"));
                        choose("-=", "subtract",label("Subtract from value","遞減"));
                    }
                    ImGui::EndCombo();
                }
                observe(widget + ".op");
                if (ImGui::GetContentRegionAvail().x>=135*dpi) ImGui::SameLine();
                ImGui::SetNextItemWidth(-1);
                if (operand.is_boolean()) {
                    auto b = operand.get<bool>();
                    if (ImGui::Checkbox("##bool",&b)) operand=b;
                    hint(b ? label("True","真") : label("False","假"));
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
        });
    }
}
} // namespace azurerender::story
#endif
