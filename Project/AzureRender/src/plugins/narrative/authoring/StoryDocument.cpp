#include "plugins/narrative/authoring/StoryDocument.hpp"
#include "StoryRules.hpp"
#include "plugins/narrative/authoring/StoryTimeline.hpp"

#include "runtime/LuaDataset.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "narrative/CommandValidation.hpp"
#include "runtime/UiCaption.hpp"

#include <algorithm>
#include <string_view>
#include <set>
#include <stdexcept>
#include <utility>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

using namespace rules;

double duration(const Json& line, double textEnd) {
    if (line.contains("command")) return 0;
    const auto result = std::max(line.at("duration").get<double>(),textEnd);
    return std::min(86400., std::max(result, lastTimelineKey(line)));
}

void checkBranches(const Json& s, const Json& line, const std::map<std::string, std::size_t>& ids) {
    const auto check = [&](const Json& row, bool choice) {
        if (row.contains("next")) {
            require(!row.contains("link") && ids.count(row.at("next").get<std::string>()), "Unknown or ambiguous next node");
        } else if (row.contains("link")) {
            require(s.contains("links") && s.at("links").contains(row.at("link").get<std::string>()), "Unknown story link");
        } else require(!choice, "Expected a choice target");
        for (const auto* field : {"when", "set"})
            if (row.contains(field)) checkValues(row.at(field), s.at("variables"), std::string_view(field) == "when");
    };
    check(line, false);
    if (!line.contains("choices")) return;
    const auto& choices = line.at("choices");
    require(choices.is_array() && choices.size() <= s.value("choiceSlots", 512u), "Too many choices");
    std::set<std::string> choiceIds;
    for (const auto& c : choices) {
        const auto id = c.value("id",std::to_string(choiceIds.size()+1));
        require(key(id) && choiceIds.insert(id).second, "Invalid or duplicate choice ID");
        fields(c, {"id", "text", "when", "set", "next", "input", "link"});
        require(label(c.at("text"), 4096), "Expected choice text");
        check(c, true);
    }
}
} // namespace

StoryDocument::StoryDocument(Json value, StoryStage stage, Catalog catalog)
    : value_(std::move(value)),
      catalog_(catalog ? std::move(catalog) : std::make_shared<const narrative::NarrativeCommandRegistry>()) {
    const auto& s = value_;
    const int version = s.value("storyVersion", 1);
    require((version == 1 || version == 2) &&
            (!s.contains("storyVersion") || (s.at("storyVersion").is_number_integer() && s.at("storyVersion") == version)),
            "Unsupported Story Document version");

    // The existing workbench also accepts purely visual v1 sequences without a game entry point.
    const bool playable = version == 2 || s.contains("start") || s.contains("revision") || s.contains("id");
    if (playable) {
        require(label(s.at("id")) && s.at("revision").is_number_integer() &&
                number(s.at("revision"), 1, 2147483647), "Missing story identity or revision");
    }
    if (s.contains("variables")) {
        const auto& vars = s.at("variables");
        require(vars.size() <= 256, "Too many story variables");
        for (const auto& item : vars.items()) require(key(item.key()), "Invalid variable name");
        checkValues(vars, vars);
    }
    if (s.contains("choiceSlots"))
        require(s.at("choiceSlots").is_number_integer() && number(s.at("choiceSlots"), 0, 512), "Invalid choice slot count");
    UiCaption::Fields captionFields;
    const bool rich = s.contains("player") && s.at("player").value("richText",false);
    if (rich && s.contains("variables"))
        for (const auto& [name,variable] : s.at("variables").items())
            captionFields.emplace(name,variable.is_string() ? variable.get<std::string>() : variable.dump());
    const double speed = s.value("charactersPerSecond", 32.);
    require(speed >= .1 && speed <= 1000, "Invalid typewriter speed");
    const auto& lines = s.at("nodes");
    require(lines.is_array() && !lines.empty() && lines.size() <= 4096, "Expected story nodes");
    for (const auto& line : lines) {
        require(label(line.at("id")) && index_.emplace(line.at("id").get<std::string>(), index_.size()).second,
                "Invalid or duplicate story node");
    }
    narrative::validateCommands(s,*catalog_);
    if (playable) require(contains(s.at("start")), "Missing story entry node");
    if (s.contains("preview")) {
        const auto& p = s.at("preview");
        fields(p, {"node", "seconds"});
        require(contains(p.at("node")) && number(p.value("seconds", 0.), 0, 86400), "Invalid story preview");
    }
    for (const auto& line : lines) {
        if (version == 2 && line.contains("command")) {
            fields(line,{"id","command"});
            textEnds_.push_back(0);
            continue;
        }
        if (line.contains("ending"))
            require(line.at("ending").is_boolean() &&
                    (!line.at("ending").get<bool>() || (!line.contains("next") && !line.contains("link") &&
                     (!line.contains("choices") || line.at("choices").empty()))), "Ending must have no forward route");
        if (rich && line.contains("choices"))
            for (const auto& choice : line.at("choices")) UiCaption(choice.at("text").get<std::string>(), captionFields);
        if (line.contains("speaker")) require(label(line.at("speaker"), 256, true), "Invalid speaker");
        if (line.contains("speakerActor")) require(s.at("cast").contains(line.at("speakerActor").get<std::string>()),
                                                   "Unknown speaker");
        require(label(line.at("text"),65536,true) && number(line.at("duration"),0,86400),
                "Invalid line or duration");
        checkBranches(s, line, index_);
        const auto& text = line.at("text").get_ref<const std::string&>();
        if (rich) textEnds_.push_back(UiCaption(text,captionFields).duration(speed));
        else {
            const auto glyphs = std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; });
            textEnds_.push_back(static_cast<double>(glyphs)/speed);
        }
        if (version == 1) nodes_.push_back({line.at("id"), duration(line, textEnds_.back()), {}, {}});
    }
    if (version == 2) {
        std::set<std::string> chapters, fragments, visited;
        const auto& outline = s.at("chapters");
        require(outline.is_array() && !outline.empty() && outline.size() <= 256, "Invalid story outline");
        for (const auto& chapter : outline) {
            fields(chapter, {"id", "title", "scenes"});
            const auto ch = chapter.at("id").get<std::string>();
            const auto& scenes = chapter.at("scenes");
            require(key(ch) && chapters.insert(ch).second && label(chapter.at("title")) &&
                    scenes.is_array() && !scenes.empty() && scenes.size() <= 256, "Invalid or repeated chapter");
            for (const auto& fragment : scenes) {
                fields(fragment, {"id", "title", "nodes"});
                const auto f = fragment.at("id").get<std::string>();
                const auto& ids = fragment.at("nodes");
                require(key(f) && fragments.insert(f).second && label(fragment.at("title")) &&
                        ids.is_array() && !ids.empty(), "Invalid or repeated fragment");
                for (const auto& ref : ids) {
                    const auto id = ref.get<std::string>();
                    require(contains(id) && visited.insert(id).second, "Unknown or repeated outline node: " + id);
                    nodes_.push_back({id, duration(node(id), textEnds_.at(index(id))), ch, f});
                }
            }
        }
        require(visited.size() == lines.size(), "Unassigned story node");
    }
    if (!stage || !(projection_ = stage(*this))) throw std::invalid_argument("Missing story projection");
    for (auto& item : nodes_)
        item.duration = std::max(item.duration,projection_->extent(node(item.id)));
}

std::size_t StoryDocument::index(const std::string& id) const {
    const auto it = index_.find(id);
    if (it == index_.end()) throw std::invalid_argument("Unknown story node: " + id);
    return it->second;
}

const Json& StoryDocument::node(const std::string& id) const {
    return value_.at("nodes").at(index(id));
}

std::string StoryDocument::speaker(const Json& line) const {
    if (line.contains("speakerActor"))
        return value_.at("cast").at(line.at("speakerActor").get<std::string>()).at("name");
    return line.value("speaker", "");
}

std::string StoryDocument::encode() const {
    auto bytes = Json{{"schemaVersion", 1}, {"value", value_}}.dump(2) + "\n";
    if (bytes.size() > lua_data::dataBudget) throw std::invalid_argument("Story exceeds the Lua byte budget");
    std::size_t remaining = lua_data::dataValues;
    lua_data::parseDataset(bytes, remaining);
    return bytes;
}
} // namespace azurerender::story
