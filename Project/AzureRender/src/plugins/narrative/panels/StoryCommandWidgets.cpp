#include "StoryCommandWidgets.hpp"
#include "StoryControls.hpp"
#include "editor/EditorContext.hpp"
#include "gameplay/contracts/TypedFields.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "ui/Widgets.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <exception>

namespace azurerender::story {
namespace {
using Json=nlohmann::json;
using Field=gameplay::Field;
using Widget=void(*)(const Field&,Json&,const ObserveField&);

std::string lower(std::string value) {
    std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return value;
}

// Legacy String schemas carry no file type. Match a field token (including
// camel case), a mounted reference or a file-valued default. Leave ordinary
// author text, e.g. "profile" and "dialogue", as free text.
bool hasToken(const std::string& id,const std::string& token) {
    if (id.size()<token.size()) return false;
    const auto start=id.size()-token.size();
    return (start==0 || !std::isalnum(static_cast<unsigned char>(id[start-1])) ||
            std::isupper(static_cast<unsigned char>(id[start]))) && lower(id.substr(start))==token;
}

bool fileField(const std::string& id) {
    for (const auto* token:{"asset","assetid","asset_id","assetref","file","filename","file_name","path","uri",
                            "resource","resourceid","resource_id",
                            "路径","文件","资源引用","资源标识"})
        if (hasToken(id,token)) return true;
    return false;
}

bool pathValue(const std::string& value) {
    if (value.empty() || value.find_first_of("\r\n")!=std::string::npos) return false;
    if (value.find(":/")!=std::string::npos || value.find(":\\")!=std::string::npos ||
        value.front()=='/' || value.front()=='\\' || value.rfind("./",0)==0 || value.rfind("../",0)==0) return true;
    return value.find('.')!=std::string::npos && assetTypeRegistry().classify(std::filesystem::u8path(value));
}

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

bool resourceChoice(const EditorContext& context,const std::string& name,const std::string& initial,
                    std::string& text,const ObserveField& observe,const Field* field) {
    const bool file=pathValue(initial) || pathValue(text);
    if (!file && !fileField(name) && (!field || !fileField(field->label))) return false;
    if (!ImGui::BeginCombo("##reference",text.empty() ? story::label("Select Asset…","選擇資產…") : text.c_str())) {
        if (!text.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s",text.c_str());
        return true;
    }
    std::size_t index=0;
    const auto option=[&](const std::string& label,const std::string& value) {
        if (field) {
            try { field->validate(value); }
            catch (const std::exception&) { return; }
        }
        ImGui::PushID(static_cast<int>(index));
        if (ImGui::Selectable(label.c_str(),text==value)) text=value;
        if (ImGui::IsItemVisible()) observe("option."+std::to_string(index));
        ImGui::PopID();
        ++index;
    };
    if (!file && (hasToken(name,"resourceid") || hasToken(name,"resource_id"))) {
        for (const auto& item : context.resourceStatuses()) if (item.exists) option(item.id,item.id);
    } else if (context.isProject()) {
        const auto& assets=context.assets().records();
        const bool byId=!file && (hasToken(name,"assetid") || hasToken(name,"asset_id") ||
                                  assets.count(text) || assets.count(initial));
        const auto& pattern=pathValue(initial) ? initial : text;
        const auto suffix=file ? lower(std::filesystem::u8path(pattern).extension().u8string()) : std::string{};
        for (const auto& [id,asset] : assets) {
            if (!suffix.empty() && lower(asset.path.extension().u8string())!=suffix) continue;
            option(asset.virtualPath,byId ? id : asset.virtualPath);
        }
    }
    if (!index) ImGui::TextDisabled(story::label("No matching assets.","找不到相符的資產。"));
    if (initial.empty() && !text.empty()) option(story::label("Clear Reference","清除參照"),"");
    ImGui::EndCombo();
    return true;
}

bool commandFields(const EditorContext& context,const gameplay::TypedFields& fields, Json& draft, const ObserveField& observe) {
    using Kind=gameplay::FieldKind;
    static const std::map<Kind,Widget> editors{
        {Kind::Boolean,booleanField}, {Kind::String,stringField},
        {Kind::Integer,numericField<std::int64_t,ImGuiDataType_S64>},
        {Kind::Number,numericField<double,ImGuiDataType_Double>}
    };
    bool valid=true;
    PropertyTable table("command.fields");
    for (const auto& field : fields.entries()) {
        ui::ScopedId id(field.id.c_str());
        table.row(field.label=="Seconds" ? label("Seconds","秒數") : field.label.c_str(),[&] {
            auto& value=draft.at(field.id);
            if (field.kind==Kind::String && field.options.empty() &&
                resourceChoice(context,field.id,field.initial.is_string() ? field.initial.get<std::string>() : "",
                               value.get_ref<std::string&>(),[&](const auto& option){observe(field.id+"."+option);},&field))
                observe(field.id);
            else editors.at(field.kind)(field,value,observe);
            if (ImGui::IsItemHovered()) {
                if (field.minimum && field.maximum)
                    ImGui::SetTooltip(label("Range: %g to %g","範圍：%g 至 %g"),*field.minimum,*field.maximum);
                else if (field.minimum) ImGui::SetTooltip(label("Minimum: %g","最小值：%g"),*field.minimum);
                else if (field.maximum) ImGui::SetTooltip(label("Maximum: %g","最大值：%g"),*field.maximum);
            }
            try { field.validate(value); }
            catch (const std::exception& e) {
                ui::statusText(e.what(),ui::StatusKind::Error);
                valid=false;
            }
        });
    }
    return valid;
}
} // namespace azurerender::story
