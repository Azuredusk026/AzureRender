#include "StoryAsset.hpp"
#include "plugins/narrative/document/StoryDocument.hpp"
#include "runtime/AssetDatabase.hpp"
#include "runtime/LuaDataset.hpp"
#include "foundation/NativeFilePath.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <string_view>

namespace azurerender::story {
using Json = nlohmann::json;
namespace fs = std::filesystem;
using Bytes = std::shared_ptr<const std::string>;

Bytes readStoryBytes(const fs::path& file, std::size_t limit, const Bytes& previous) {
    const auto path = nativeFilePath(file);
    if (fs::is_symlink(path) || !fs::is_regular_file(path))
        throw std::invalid_argument("Expected a regular project file: " + file.filename().u8string());
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > limit)
        throw std::invalid_argument("Missing or oversized story asset: " + file.filename().u8string());
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(bytes.data(), size) || input.peek() != std::ifstream::traits_type::eof() || input.bad())
        throw std::invalid_argument("Story asset changed while reading: " + file.filename().u8string());
    if (previous && *previous == bytes) return previous;
    return std::make_shared<const std::string>(std::move(bytes));
}

bool isStoryPath(const std::string& path) {
    const std::string_view suffix(assetExtension);
    return path.size() > suffix.size() && std::equal(suffix.rbegin(), suffix.rend(), path.rbegin(),
        [](char lower, char ch) { return lower == (ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch); });
}

const AssetRecord& storyRecord(const AssetDatabase& assets, const std::string& reference) {
    const auto id = reference.find(":/") == reference.npos ? reference : assets.idForPath(reference);
    const auto found = assets.records().find(id);
    if (found == assets.records().end() || found->second.virtualPath.rfind("assets:/",0) != 0 ||
        !isStoryPath(found->second.virtualPath))
        throw std::invalid_argument("Select a Story Asset in the project's Assets folder.");
    const auto& record = found->second;
    if (assets.project().resolve(record.virtualPath) != record.path)
        throw std::invalid_argument("The Story Asset moved. Refresh Project and open it again.");
    return record;
}

narrative::NarrativeProgram::Catalog assetCommands() {
    static const auto catalog = [] {
        auto commands = std::make_shared<narrative::NarrativeCommandRegistry>();
        commands->add({
            {"id","Wait"}, {"title","Wait"}, {"category","Timing"}, {"handler","story.wait"},
            {"execution","await"}, {"color","#9e8cef"},
            {"inputs",Json::array({{{"id","in"},{"label","In"}}})},
            {"outputs",Json::array({{{"id","done"},{"label","Done"}}})},
            {"parameters",Json::array({{{"id","seconds"},{"type","number"},{"label","Seconds"},
                                        {"minimum",0.},{"maximum",86400.},{"default",1.}}})}
        });
        return commands;
    }();
    return catalog;
}

Json unpackAsset(Json value, Json* positions) {
    if (value.value("storyVersion",1) != 2)
        throw std::invalid_argument("Expected a Story v2 asset.");
    if (!value.contains("editorPositions")) {
        if (positions) *positions = Json::object();
        return value;
    }
    auto points = std::move(value.at("editorPositions"));
    value.erase("editorPositions");
    if (!points.is_object() || points.size() > 4096)
        throw std::invalid_argument("Invalid Story Graph layout.");
    std::set<std::string> ids;
    for (const auto& node : value.at("nodes")) ids.insert(node.at("id"));
    for (const auto& [name, point] : points.items()) {
        if (!ids.count(name) || !point.is_array() || point.size()!=2 ||
            !point[0].is_number() || !point[1].is_number() ||
            !(std::abs(point[0].get<double>())<=1.e7 && std::abs(point[1].get<double>())<=1.e7))
            throw std::invalid_argument("Invalid Story Graph position for " + name);
    }
    if (positions) *positions = std::move(points);
    return value;
}

std::shared_ptr<const narrative::NarrativeProgram> compileAsset(const Json& graph) {
    const StoryDocument document(graph, {programProjection}, assetCommands());
    return std::make_shared<const narrative::NarrativeProgram>(document.value(), document.catalog());
}

std::shared_ptr<const narrative::NarrativeProgram> loadAsset(const AssetDatabase& db, const std::string& reference) {
    const auto& record = storyRecord(db, reference);
    const auto bytes = readStoryBytes(db.resolveReference(record.id), lua_data::dataBudget);
    auto remaining = lua_data::dataValues;
    return compileAsset(unpackAsset(lua_data::parseDataset(*bytes, remaining)));
}
} // namespace azurerender::story
