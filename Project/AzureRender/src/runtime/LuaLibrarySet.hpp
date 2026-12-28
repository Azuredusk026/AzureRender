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
    struct Table {
        std::string name, asset;
        std::vector<std::string> modules;
    };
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
    std::size_t moduleCount = 0;
    std::set<std::string> physical;
    const auto dataFile = [&](const std::string& reference) {
        const auto marker = reference.find(":/");
        auto normalized = reference;
#ifdef _WIN32
        for (char& c : normalized)
            if (c>='A' && c<='Z') c = static_cast<char>(c-'A'+'a');
#endif
        if (marker == std::string::npos || !marker || reference.find('\0') != std::string::npos ||
            reference.find_first_of(":\\", marker+2)!=std::string::npos ||
            reference.find("//")!=std::string::npos || reference.find("/./")!=std::string::npos ||
            reference.find("/../")!=std::string::npos ||
            std::filesystem::u8path(reference).extension()!=kLuaDataExtension ||
            !physical.insert(std::move(normalized)).second)
            throw std::invalid_argument("Expected a unique, mounted Lua data reference: "+reference);
    };
    for (const auto& item : document.at("tables")) {
        if (!item.is_object() || item.size() != (item.contains("modules") ? 3 : 2) || !item.contains("name") || !item.contains("asset")
            || !item.at("name").is_string() || !item.at("asset").is_string())
            throw std::invalid_argument("Expected a Lua data table name and asset");
        const auto& name = item.at("name").get_ref<const std::string&>();
        const auto& asset = item.at("asset").get_ref<const std::string&>();
        if (name.empty() || name.size() > 64 || (name.front() >= '0' && name.front() <= '9')
            || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_0123456789") != std::string::npos
            || !names.insert(name).second)
            throw std::invalid_argument("Invalid or repeated Lua data table name: " + name);
        dataFile(asset);
        auto& descriptor = result.tables.emplace_back(LuaLibrarySet::Table{name,asset,{}});
        if (item.contains("modules")) {
            const auto& modules = item.at("modules");
            if (!modules.is_array() || modules.empty() || modules.size() > 256 - moduleCount)
                throw std::invalid_argument("Expected 1 to 256 Lua data modules per library set");
            moduleCount += modules.size();
            for (const auto& child : modules) {
                const auto& file=child.get_ref<const std::string&>();
                dataFile(file);
                descriptor.modules.push_back(file);
            }
        }
    }
    return result;
}

inline std::vector<std::string> luaLibraryReferences(const nlohmann::json& document) {
    auto set = parseLuaLibrarySet(document);
    for (auto& table : set.tables) {
        set.libraries.push_back(std::move(table.asset));
        for (auto& file : table.modules) set.libraries.push_back(std::move(file));
    }
    return std::move(set.libraries);
}
}
