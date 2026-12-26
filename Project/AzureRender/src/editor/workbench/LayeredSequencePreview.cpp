#include "editor/workbench/LayeredSequencePreview.hpp"

#include "editor/EditorContext.hpp"
#include "runtime/Layered2DCommands.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using Json = nlohmann::json;

std::string readTable(const EditorContext& context, const std::string& asset, const char* extension,
                      std::size_t limit) {
    const auto path = context.assets().resolveReference(asset);
    if (path.extension() != extension) throw std::invalid_argument("Unexpected sequence file type");
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size < 0 || static_cast<std::uintmax_t>(size) > limit)
        throw std::invalid_argument("Missing or oversized sequence data");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    file.seekg(0);
    if (!file.read(bytes.data(), size) || file.peek() != std::ifstream::traits_type::eof() || file.bad())
        throw std::invalid_argument("Sequence file changed while reading");
    return bytes;
}

std::string identity(const Json& row) {
    const auto command = row.at(0).get<std::string>();
    if (command == "pose" || command == "light") return command + ":" + row.at(1).dump();
    return command;
}

// Match the director's independent node sample. There is no incoming branch on
// a seek, so the transition from the previous playing node is intentionally absent.
Json sample(const Json& story, const Json& node, double seconds) {
    const auto& preset = story.at("presets").at(node.at("preset").get<std::string>());
    if (!preset.is_array() || preset.empty() || preset.size() >= 320)
        throw std::invalid_argument("Missing or oversized visual preset");
    auto rows = Json::array({Json::array({"reset"})});
    std::map<std::string, std::size_t> indices;
    for (const auto& row : preset) {
        const auto key = identity(row);
        if (key == "reset" && &row == &preset.front()) continue;
        if (key == "reset" || !indices.emplace(key, rows.size()).second)
            throw std::invalid_argument("Duplicate command in visual preset");
        rows.push_back(row);
    }
    if (node.contains("tracks")) {
        const auto& tracks = node.at("tracks");
        if (!tracks.is_array()) throw std::invalid_argument("Expected a track array");
        for (const auto& track : tracks) {
            const double start = track.at("start"), end = track.at("end");
            const auto ease = track.value("ease", "linear");
            const auto& a = track.at("from");
            const auto& b = track.at("to");
            const auto key = identity(b);
            auto& target = rows.at(indices.at(key));
            if (!(start >= 0 && end > start && end <= 86400) || (ease != "smooth" && ease != "linear") ||
                identity(a) != key || a.size() != b.size() || b.size() != target.size())
                throw std::invalid_argument("Invalid sequence tween");
            if (seconds < start) continue;
            if (seconds >= end) { target = b; continue; }
            auto f = (seconds - start) / (end - start);
            if (ease == "smooth") f = f*f*(3.0 - 2.0*f);
            target = a;
            const std::size_t offset = b[0] == "pose" || b[0] == "light" ? 2 : 1;
            for (std::size_t i = offset; i < b.size(); ++i) {
                if (b[0] == "pose" && i == 6) continue;
                const double initial = a.at(i);
                target[i] = initial + f*(b.at(i).get<double>() - initial);
            }
        }
    }
    const auto cycle = [&](const char* name, bool blink) {
        if (!node.contains(name)) return;
        const auto& actor = node.at(name);
        const double period = actor.at("period");
        const double width = blink ? actor.at("closedFor").get<double>() : period * .5;
        if (!(period >= .001 && period <= 86400 && width >= 0 && width <= period))
            throw std::invalid_argument("Invalid variant cycle");
        auto& pose = rows.at(indices.at("pose:" + actor.at("item").dump()));
        if (std::fmod(seconds, period) >= period - width) pose.at(6) = actor.at("variant");
    };
    const auto& text = node.at("text").get_ref<const std::string&>();
    const auto glyphs = std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; });
    if (seconds * story.value("charactersPerSecond", 32.0) < static_cast<double>(glyphs)) cycle("mouth", false);
    cycle("blink", true);
    return rows;
}
} // namespace

void LayeredSequencePreview::bind(const EditorContext& context, std::shared_ptr<const Layered2DScene> scene) {
    if (!scene || !context.isProject()) { *this = {}; return; }
    try {
        for (const auto& node : context.scene().nodes) {
            const auto script = context.componentData(node.id, "azure.script");
            if (!script.is_object() || !script.value("enabled", true)) continue;
            const auto manifest = script.value("librarySet", "");
            if (manifest.empty()) continue;
            const auto set = parseLuaLibrarySet(Json::parse(readTable(context, manifest, kLuaLibrarySetExtension, 1024*1024)));
            for (const auto& table : set.tables) {
                if (table.name != "story") continue;
                std::size_t remaining = lua_data::dataValues;
                auto value = lua_data::parseDataset(readTable(context, table.asset, kLuaDataExtension,
                                                              lua_data::dataBudget), remaining);
                if (!value.contains("presets") || !value.contains("nodes")) continue;
                if (scene_ == scene && value == story_) return;
                load(std::move(scene), std::move(value));
                return;
            }
        }
        *this = {};
    } catch (const std::exception& e) {
        *this = {};
        error_ = e.what();
    }
}

void LayeredSequencePreview::load(std::shared_ptr<const Layered2DScene> scene, Json story) {
    if (!scene || !story.at("nodes").is_array() || !story.at("presets").is_object())
        throw std::invalid_argument("Expected a layered sequence");
    std::vector<Node> nodes;
    std::set<std::string> ids;
    for (const auto& row : story.at("nodes")) {
        const auto id = row.at("id").get<std::string>();
        const double duration = row.at("duration");
        if (id.empty() || id.size() > 256 || id.find('\0') != std::string::npos || !ids.insert(id).second ||
            !(duration >= 0 && duration <= 86400)) throw std::invalid_argument("Invalid sequence node");
        nodes.push_back({id, duration});
    }
    *this = {};
    nodes_ = std::move(nodes);
    scene_ = std::move(scene);
    story_ = std::move(story);
}

void LayeredSequencePreview::seek(const Cursor& position) {
    if (position.id.empty()) { cursor_ = {}; frame_.reset(); return; }
    const auto it = std::find_if(nodes_.begin(), nodes_.end(), [&](const auto& n) { return n.id == position.id; });
    if (it == nodes_.end() || !(position.seconds >= 0 && position.seconds <= 86400))
        throw std::invalid_argument("Unknown sequence node or invalid time");
    auto next = std::make_shared<Layered2DState>();
    const auto& node = story_.at("nodes").at(static_cast<std::size_t>(it - nodes_.begin()));
    applyLayered2DCommands(*scene_, *next, sample(story_, node, position.seconds));
    cursor_ = position;
    frame_ = std::move(next);
}

Json LayeredSequencePreview::describe() const {
    auto nodes = Json::array();
    for (const auto& node : nodes_) nodes.push_back({{"id", node.id}, {"duration", node.duration}});
    return {{"nodes", nodes}, {"node", cursor_.id}, {"seconds", cursor_.seconds}, {"error", error_}};
}
} // namespace azurerender
