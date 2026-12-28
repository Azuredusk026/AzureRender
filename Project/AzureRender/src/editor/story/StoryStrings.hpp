#pragma once
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace azurerender::story {
// Keys refer to authored identifiers. Two equal lines can have different
// translations. An explicit choice id survives insertion and reordering.
inline nlohmann::json stringTable(const nlohmann::json& document) {
    using Json = nlohmann::json;
    auto strings = Json::object();
    auto copy = [&](const std::string& key, const Json& value, const char* field) {
        if (value.contains(field)) strings[key] = value.at(field);
    };
    for (const auto& line : document.at("nodes")) {
        const auto id = line.at("id").get<std::string>();
        copy("line/"+id,line,"text");
        copy("speaker/"+id,line,"speaker");
        if (line.contains("choices")) {
            unsigned index = 0;
            for (const auto& c : line.at("choices")) {
                const auto key = c.value("id",std::to_string(++index));
                copy("choice/"+id+"/"+key,c,"text");
            }
        }
    }
    if (document.contains("player")) {
        const auto& player = document.at("player");
        copy("title",player,"title");
        copy("subtitle",player,"subtitle");
    }
    if (document.contains("cast"))
        for (const auto& [id,actor] : document.at("cast").items()) copy("cast/"+id,actor,"name");
    if (document.contains("chapters"))
        for (const auto& chapter : document.at("chapters")) {
            copy("chapter/"+chapter.at("id").get<std::string>(),chapter,"title");
            for (const auto& scene : chapter.at("scenes"))
                copy("scene/"+scene.at("id").get<std::string>(),scene,"title");
        }
    if (document.contains("hotspots"))
        for (const auto& area : document.at("hotspots"))
            copy("hotspot/"+area.at("id").get<std::string>(),area,"label");
    if (document.contains("gallery"))
        for (const auto& item : document.at("gallery"))
            copy("gallery/"+item.at("id").get<std::string>(),item,"title");
    const auto dictionary = [&](const Json& data, const char* name, const std::string& prefix) {
        if (data.contains(name))
            for (const auto& [id,value] : data.at(name).items()) strings[prefix+id] = value;
    };
    dictionary(document,"messages","message/");
    const auto locale = document.value("localization",Json::object());
    dictionary(locale,"labels","ui/");
    dictionary(locale,"phrases","phrase/");
    return Json{{"schemaVersion",1},{"value",{{"story",document.at("id")},{"revision",document.at("revision")},
        {"locale",locale.value("source","und")},{"strings",std::move(strings)}}}};
}

// Export to a new translator handoff. The source assets and previous work
// stay untouched. No caller-supplied path can redirect an export.
inline nlohmann::json exportStrings(const std::filesystem::path& project, const nlohmann::json& document) {
    namespace fs = std::filesystem;
    if (project.empty()) throw std::invalid_argument("Save a project before exporting strings");
    const auto table = stringTable(document);
    const auto text = table.dump(2)+"\n";
    const auto root = fs::canonical(project.parent_path());
    const auto dir = root/"Translations";
    if (fs::is_symlink(dir)) throw std::invalid_argument("Linked translation directory");
    fs::create_directories(dir);
    if (fs::canonical(dir).parent_path()!=root) throw std::invalid_argument("Translation directory outside project");
    for (int i=1; i<=9999; ++i) {
        const auto path = dir/("strings-"+std::to_string(i)+".azluadata");
        if (fs::exists(path) || fs::is_symlink(path)) continue;
        std::ofstream file(path,std::ios::binary);
        file << text;
        file.close();
        if (!file) {
            std::error_code ec;
            fs::remove(path,ec);
            throw std::runtime_error("String table export failed");
        }
        return {{"path",path.generic_u8string()},{"count",table.at("value").at("strings").size()}};
    }
    throw std::runtime_error("Translation export directory is full");
}
}
