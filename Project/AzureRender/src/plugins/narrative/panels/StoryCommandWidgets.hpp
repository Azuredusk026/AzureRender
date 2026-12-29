#pragma once

#include <cstdint>
#include <functional>
#include <imgui.h>
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace azurerender::gameplay { class TypedFields; }
namespace azurerender::story {
inline ImVec4 commandTint(std::uint32_t rgb) {
    return {float((rgb>>16)&255u)/255, float((rgb>>8)&255u)/255, float(rgb&255u)/255, 1};
}
using ObserveField=std::function<void(const std::string&)>;
bool commandFields(const gameplay::TypedFields& fields, nlohmann::json& draft, const ObserveField& observe);
}
