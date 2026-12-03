#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace azurerender {
inline constexpr const char* kLuaLibrarySetExtension = ".azlualibs";

inline std::vector<std::string> luaLibraryReferences(const nlohmann::json& document) {
    if (!document.is_object() || document.size() != 2
        || !document.contains("schemaVersion") || !document.at("schemaVersion").is_number_integer()
        || document.at("schemaVersion") != 1
        || !document.contains("libraries") || !document.at("libraries").is_array()
        || document.at("libraries").size() > 16) {
        throw std::invalid_argument("Expected Lua library set schema version 1 with at most 16 libraries");
    }

    std::vector<std::string> libraries;
    std::set<std::string> unique;
    for (const auto& value : document.at("libraries")) {
        const auto reference = value.get<std::string>();
        if (reference.empty() || reference.find(":/") == std::string::npos
            || std::filesystem::u8path(reference).extension() != ".lua"
            || !unique.insert(reference).second) {
            throw std::invalid_argument("Expected a unique, mounted Lua library reference: " + reference);
        }
        libraries.push_back(reference);
    }
    return libraries;
}
}
