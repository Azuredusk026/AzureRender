#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
inline constexpr const char* kLuaLibrarySetExtension = ".azlualibs";
inline constexpr const char* kLuaDataExtension = ".azluadata";

struct LuaLibrarySet {
    struct Table { std::string name, asset; };
    std::vector<std::string> libraries;
    std::vector<Table> tables;
};

inline LuaLibrarySet parseLuaLibrarySet(const nlohmann::json& document) {
    const bool tables = document.contains("schemaVersion") && document.at("schemaVersion") == 2;
    if (!document.is_object() || document.size() != (tables ? 3 : 2)
        || !document.contains("schemaVersion") || !document.at("schemaVersion").is_number_integer()
        || (!tables && document.at("schemaVersion") != 1)
        || !document.contains("libraries") || !document.at("libraries").is_array()
        || document.at("libraries").size() > 16) {
        throw std::invalid_argument("Expected Lua library set version 1 or 2 with at most 16 libraries");
    }

    LuaLibrarySet result;
    std::set<std::string> unique;
    for (const auto& value : document.at("libraries")) {
        const auto reference = value.get<std::string>();
        if (reference.empty() || reference.find(":/") == std::string::npos
            || std::filesystem::u8path(reference).extension() != ".lua"
            || !unique.insert(reference).second) {
            throw std::invalid_argument("Expected a unique, mounted Lua library reference: " + reference);
        }
        result.libraries.push_back(reference);
    }
    if (!tables) return result;
    if (!document.contains("tables") || !document.at("tables").is_array()
        || document.at("tables").empty() || document.at("tables").size() > 16)
        throw std::invalid_argument("Lua library set version 2 requires 1 to 16 data tables");
    std::set<std::string> names;
    for (const auto& item : document.at("tables")) {
        if (!item.is_object() || item.size() != 2 || !item.contains("name") || !item.contains("asset")
            || !item.at("name").is_string() || !item.at("asset").is_string())
            throw std::invalid_argument("Expected a Lua data table name and asset");
        const auto& name = item.at("name").get_ref<const std::string&>();
        const auto& asset = item.at("asset").get_ref<const std::string&>();
        if (name.empty() || name.size() > 64 || (name.front() >= '0' && name.front() <= '9')
            || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") != std::string::npos
            || !names.insert(name).second)
            throw std::invalid_argument("Invalid or repeated Lua data table name: " + name);
        if (asset.find(":/") == std::string::npos || asset.find(":/") == 0
            || asset.find('\0') != std::string::npos || std::filesystem::u8path(asset).extension() != kLuaDataExtension
            || !unique.insert(asset).second)
            throw std::invalid_argument("Expected a unique, mounted Lua data reference: " + asset);
        result.tables.push_back({name, asset});
    }
    return result;
}

inline std::vector<std::string> luaLibraryReferences(const nlohmann::json& document) {
    auto set = parseLuaLibrarySet(document);
    for (auto& table : set.tables) set.libraries.push_back(std::move(table.asset));
    return std::move(set.libraries);
}
}
