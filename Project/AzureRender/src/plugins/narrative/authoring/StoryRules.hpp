#pragma once

#include <algorithm>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace azurerender::story::rules {
using Json = nlohmann::json;

inline void require(bool ok, const std::string& why) {
    if (!ok) throw std::invalid_argument(why);
}

inline void fields(const Json& data, std::initializer_list<const char*> allowed) {
    require(data.is_object(), "Expected a story object");
    for (const auto& [k, v] : data.items())
        require(std::find(allowed.begin(), allowed.end(), k) != allowed.end(), "Unknown story field: " + k);
}

inline bool key(const std::string& s) {
    return !s.empty() && s.size() <= 64 &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}

inline bool label(const Json& v, std::size_t maxBytes = 256, bool empty = false) {
    if (!v.is_string()) return false;
    const auto& text = v.get_ref<const std::string&>();
    return (empty || !text.empty()) && text.size() <= maxBytes && text.find('\0') == std::string::npos;
}

inline bool number(const Json& v, double low, double high) {
    return v.is_number() && v.get<double>() >= low && v.get<double>() <= high;
}

inline void checkValues(const Json& values, const Json& variables, bool condition = false) {
    require(values.is_object(), "Expected story variables");
    for (const auto& [name, v] : values.items()) {
        require(variables.contains(name), "Unknown story variable: " + name);
        const auto& declared = variables.at(name);
        if (v.is_object()) {
            require(!declared.is_object() && v.size() == 2 && v.contains("op") && v.contains("value"),
                    "Invalid variable expression: " + name);
            const auto op = v.at("op").get<std::string>();
            const bool arithmetic = op == "+=" || op == "-=" || op == "+" || op == "-";
            const bool relation = op == ">=" || op == ">" || op == "<=" || op == "<";
            require(condition ? (op == "==" || op == "!=" || (relation && declared.is_number()))
                              : (arithmetic && declared.is_number()), "Invalid variable expression: " + name);
            const auto& value = v.at("value");
            require((value.is_number() && declared.is_number() && number(value, -9007199254740991., 9007199254740991.)) ||
                    (value.is_string() && declared.is_string() && label(value, 4096, true)) ||
                    (value.is_boolean() && declared.is_boolean()), "Invalid variable expression: " + name);
        } else {
            require((v.is_number() && declared.is_number() && number(v, -9007199254740991., 9007199254740991.)) ||
                    (v.is_string() && declared.is_string() && label(v, 4096, true)) ||
                    (v.is_boolean() && declared.is_boolean()), "Invalid variable type: " + name);
        }
    }
}

} // namespace azurerender::story::rules
