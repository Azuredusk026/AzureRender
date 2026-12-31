#pragma once

#include <cstdint>
#include <functional>
#include <imgui.h>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender { class EditorContext; }
namespace azurerender::gameplay { class TypedFields; struct Field; }
namespace azurerender::story {
inline ImVec4 commandTint(std::uint32_t rgb) {
    return {float((rgb>>16)&255u)/255, float((rgb>>8)&255u)/255, float(rgb&255u)/255, 1};
}
using ObserveField=std::function<void(const std::string&)>;
bool resourceChoice(const EditorContext&,const std::string& name,const std::string& initial,
                    std::string& text,const ObserveField& observe,const gameplay::Field* field=nullptr);
bool commandFields(const EditorContext& context,const gameplay::TypedFields& fields,
                   nlohmann::json& draft,const ObserveField& observe);
}
