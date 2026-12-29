#include "StoryCommandWidgets.hpp"
#include "gameplay/contracts/TypedFields.hpp"
#include "ui/Widgets.hpp"

#include <map>
#include <exception>

namespace azurerender::story {
namespace {
using Json=nlohmann::json;
using Field=gameplay::Field;
using Widget=void(*)(const Field&,Json&,const ObserveField&);

void booleanField(const Field& field, Json& value, const ObserveField& observe) {
    auto checked=value.get<bool>();
    if (ImGui::Checkbox("##value",&checked)) value=checked;
    observe(field.id);
}

template<class T, ImGuiDataType Kind>
void numericField(const Field& field, Json& value, const ObserveField& observe) {
    T number=value.get<T>();
    const T step=1, fast=10;
    if (ImGui::InputScalar("##value",Kind,&number,&step,&fast)) value=number;
    observe(field.id);
}

void stringField(const Field& field, Json& value, const ObserveField& observe) {
    auto& text=value.get_ref<std::string&>();
    if (field.options.empty()) {
        ui::inputText("##value",text);
        observe(field.id);
        return;
    }
    const bool open=ImGui::BeginCombo("##value",text.c_str());
    if (open) {
        for (std::size_t i=0;i<field.options.size();++i) {
            const auto& choice=field.options[i];
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(choice.c_str(),choice==text)) text=choice;
            observe(field.id+"."+std::to_string(i));
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    observe(field.id);
}
}

bool commandFields(const gameplay::TypedFields& fields, Json& draft, const ObserveField& observe) {
    using Kind=gameplay::FieldKind;
    static const std::map<Kind,Widget> editors{
        {Kind::Boolean,booleanField}, {Kind::String,stringField},
        {Kind::Integer,numericField<std::int64_t,ImGuiDataType_S64>},
        {Kind::Number,numericField<double,ImGuiDataType_Double>}
    };
    bool valid=true;
    for (const auto& field : fields.entries()) {
        ImGui::PushID(field.id.c_str());
        ImGui::TextUnformatted(field.label.c_str());
        if (field.minimum || field.maximum) {
            ImGui::SameLine();
            if (field.minimum && field.maximum) ImGui::TextDisabled("[%g, %g]",*field.minimum,*field.maximum);
            else if (field.minimum) ImGui::TextDisabled(">= %g",*field.minimum);
            else ImGui::TextDisabled("<= %g",*field.maximum);
        }
        ImGui::SetNextItemWidth(-1);
        auto& value=draft.at(field.id);
        editors.at(field.kind)(field,value,observe);
        try { field.validate(value); }
        catch (const std::exception& e) {
            ui::statusText(e.what(),ui::StatusKind::Error);
            valid=false;
        }
        ImGui::PopID();
    }
    return valid;
}
} // namespace azurerender::story
