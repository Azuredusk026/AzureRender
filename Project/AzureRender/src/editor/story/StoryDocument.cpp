#include "editor/story/StoryDocument.hpp"

#include "runtime/LuaDataset.hpp"
#include "runtime/Layered2DCommands.hpp"

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <set>
#include <stdexcept>
#include <utility>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

void require(bool ok, const std::string& why) {
    if (!ok) throw std::invalid_argument(why);
}

void fields(const Json& data, std::initializer_list<const char*> allowed) {
    require(data.is_object(), "Expected a story object");
    for (const auto& [k, v] : data.items())
        require(std::find(allowed.begin(), allowed.end(), k) != allowed.end(), "Unknown story field: " + k);
}

bool key(const std::string& s) {
    return !s.empty() && s.size() <= 64 &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}

bool label(const Json& v, std::size_t maxBytes = 256, bool empty = false) {
    if (!v.is_string()) return false;
    const auto& text = v.get_ref<const std::string&>();
    return (empty || !text.empty()) && text.size() <= maxBytes && text.find('\0') == std::string::npos;
}

bool number(const Json& v, double low, double high) {
    return v.is_number() && v.get<double>() >= low && v.get<double>() <= high;
}

bool level(const std::string& path) {
    const auto split = path.find(":/");
    return split != std::string::npos && key(path.substr(0, split)) && path.size() <= 1024 &&
        path.find_first_of(":\\", split+2) == std::string::npos && path.find("..") == std::string::npos &&
        path.find('\0') == std::string::npos && std::filesystem::u8path(path).extension() == ".azurelevel";
}

double duration(const Json& line, double speed) {
    const auto& s = line.at("text").get_ref<const std::string&>();
    const auto glyphs = std::count_if(s.begin(), s.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; });
    double result = std::max({line.at("duration").get<double>(), line.value("transition", 0.),
                              static_cast<double>(glyphs) / speed});
    if (line.contains("tracks"))
        for (const auto& t : line.at("tracks")) result = std::max(result, t.at("end").get<double>());
    return std::min(86400., result);
}

void checkValues(const Json& values, const Json& variables) {
    require(values.is_object(), "Expected story variables");
    for (const auto& [name, v] : values.items()) {
        require(variables.contains(name), "Unknown story variable: " + name);
        const auto& declared = variables.at(name);
        require((v.is_number() && declared.is_number() && number(v, -9007199254740991., 9007199254740991.)) ||
                (v.is_string() && declared.is_string() && label(v, 4096, true)) ||
                (v.is_boolean() && declared.is_boolean()), "Invalid variable type: " + name);
    }
}

void checkBranches(const Json& s, const Json& line, const std::map<std::string, std::size_t>& ids) {
    const auto check = [&](const Json& row, bool choice) {
        if (row.contains("next")) {
            require(!row.contains("link") && ids.count(row.at("next").get<std::string>()), "Unknown or ambiguous next node");
        } else if (row.contains("link")) {
            require(s.contains("links") && s.at("links").contains(row.at("link").get<std::string>()), "Unknown story link");
        } else require(!choice, "Expected a choice target");
        for (const auto* field : {"when", "set"})
            if (row.contains(field)) checkValues(row.at(field), s.at("variables"));
    };
    check(line, false);
    if (!line.contains("choices")) return;
    const auto& choices = line.at("choices");
    require(choices.is_array() && choices.size() <= s.value("choiceSlots", 4u), "Too many choices");
    for (const auto& c : choices) {
        fields(c, {"text", "when", "set", "next", "link"});
        require(label(c.at("text"), 4096), "Expected choice text");
        check(c, true);
    }
}
} // namespace

StoryDocument::StoryDocument(Json value, const Layered2DScene& scene) : value_(std::move(value)) {
    const auto& s = value_;
    const int version = s.value("storyVersion", 1);
    require((version == 1 || version == 2) &&
            (!s.contains("storyVersion") || (s.at("storyVersion").is_number_integer() && s.at("storyVersion") == version)),
            "Unsupported Story Document version");
    if (version == 2) {
        fields(s, {"storyVersion", "id", "revision", "start", "nodes", "presets", "chapters", "cast", "skin",
                   "links", "saveSlot", "variables", "charactersPerSecond", "choiceSlots", "messages", "preview"});
        validateCast(scene);
    } else require(!s.contains("cast") && !s.contains("skin") && !s.contains("links") && !s.contains("chapters"),
                   "Cast, outline, skins and links require Story Document v2");

    // The existing workbench also accepts purely visual v1 sequences without a game entry point.
    const bool playable = version == 2 || s.contains("start") || s.contains("revision") || s.contains("id");
    if (playable) {
        require(label(s.at("id")) && s.at("revision").is_number_integer() &&
                number(s.at("revision"), 1, 2147483647), "Missing story identity or revision");
        const auto slot = s.value("saveSlot", "visual-novel");
        require(key(slot) && slot.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos &&
                (!s.contains("links") || slot.size() <= 59), "Invalid save slot");
    }
    if (s.contains("variables")) {
        const auto& vars = s.at("variables");
        require(vars.size() <= 256, "Too many story variables");
        for (const auto& item : vars.items()) require(key(item.key()), "Invalid variable name");
        checkValues(vars, vars);
    }
    if (s.contains("messages")) {
        const auto& messages = s.at("messages");
        fields(messages, {"saved", "loaded", "saveFailed", "loadFailed", "audioUnavailable", "ending", "linkFailed"});
        for (const auto& msg : messages) require(label(msg,1024,true), "Invalid story message");
    }
    if (s.contains("choiceSlots"))
        require(s.at("choiceSlots").is_number_integer() && number(s.at("choiceSlots"), 0, 4), "Invalid choice slot count");
    const double speed = s.value("charactersPerSecond", 32.);
    require(speed >= .1 && speed <= 1000, "Invalid typewriter speed");
    const auto& lines = s.at("nodes");
    require(lines.is_array() && !lines.empty() && lines.size() <= 4096 && s.at("presets").is_object(),
            "Expected story nodes and visual presets");
    for (const auto& [name, rows] : s.at("presets").items()) {
        require(label(name) && rows.is_array() && !rows.empty() && rows.size() < 320, "Invalid visual preset");
        Layered2DState scratch;
        applyLayered2DCommands(scene, scratch, rows);
        require(!scratch.seconds, "Node time is reserved for the story sampler");
    }
    for (const auto& line : lines) {
        require(label(line.at("id")) && index_.emplace(line.at("id").get<std::string>(), index_.size()).second,
                "Invalid or duplicate story node");
    }
    if (playable) require(contains(s.at("start")), "Missing story entry node");
    if (s.contains("preview")) {
        const auto& p = s.at("preview");
        fields(p, {"node", "seconds"});
        require(contains(p.at("node")) && number(p.value("seconds", 0.), 0, 86400), "Invalid story preview");
    }
    if (s.contains("links")) {
        require(s.at("links").is_object() && s.at("links").size() <= 64, "Invalid link table");
        for (const auto& [id, route] : s.at("links").items()) {
            fields(route, {"level", "returnLevel", "resume"});
            require(key(id) && level(route.at("level")) && level(route.at("returnLevel")) &&
                    contains(route.at("resume")), "Invalid activity route: " + id);
        }
    }
    for (const auto& line : lines) {
        if (version == 2)
            fields(line, {"id", "preset", "speaker", "speakerActor", "text", "duration", "transition", "actors",
                          "theme", "next", "link", "choices", "set", "audio", "tracks", "blink", "mouth"});
        else require(!line.contains("actors") && !line.contains("speakerActor") && !line.contains("theme"),
                     "Cast and themes require Story Document v2");
        if (playable) require(line.contains("speaker") != line.contains("speakerActor"), "Expected one speaker field");
        if (line.contains("speaker")) require(label(line.at("speaker"), 256, true), "Invalid speaker");
        if (line.contains("speakerActor")) require(s.at("cast").contains(line.at("speakerActor").get<std::string>()),
                                                   "Unknown speaker");
        require(label(line.at("text"), 65536, true) && number(line.at("duration"), 0, 86400) &&
                number(line.value("transition", 0.), 0, 86400), "Invalid line or duration");
        if (line.contains("theme")) {
            const auto& themes = s.at("skin").at("themes");
            require(std::find(themes.begin(), themes.end(), line.at("theme")) != themes.end(), "Unknown theme");
        }
        if (line.contains("audio")) {
            const auto& cues = line.at("audio");
            require(cues.is_array() && cues.size() <= 64, "Invalid sound cues");
            std::set<std::string> sources;
            for (const auto& cue : cues) {
                fields(cue, {"entity", "volume", "fadeSeconds"});
                require(label(cue.at("entity")) && sources.insert(cue.at("entity")).second &&
                        number(cue.at("volume"), 0, 1) && number(cue.value("fadeSeconds", 0.), 0, 10),
                        "Invalid or repeated audio cue");
            }
        }
        checkBranches(s, line, index_);
        validateNode(scene, line);
        if (version == 1) nodes_.push_back({line.at("id"), duration(line, speed), {}, {}});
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
                    nodes_.push_back({id, duration(node(id), speed), ch, f});
                }
            }
        }
        require(visited.size() == lines.size(), "Unassigned story node");
    }
}

void StoryDocument::validateCast(const Layered2DScene& scene) {
    const auto& skin = value_.at("skin");
    fields(skin, {"root", "ui", "themes", "theme", "colors"});
    require(key(skin.at("root")) && !scene.ui.empty() && skin.at("ui") == scene.ui, "Story skin must match the layered UI");
    const auto& themes = skin.at("themes");
    require(themes.is_array() && !themes.empty() && themes.size() <= 32, "Expected available themes");
    std::set<std::string> known;
    for (const auto& theme : themes) require(key(theme) && known.insert(theme).second, "Invalid or repeated theme");
    require(known.count(skin.at("theme")), "Invalid default theme");
    const auto& colors = skin.at("colors");
    require(colors.is_object() && colors.size() <= 64, "Invalid skin palette");
    for (const auto& [name, v] : colors.items()) {
        const auto hex = v.get<std::string>();
        require(key(name) && hex.size() == 7 && hex.front() == '#' &&
                hex.find_first_not_of("abcdefABCDEF0123456789", 1) == std::string::npos, "Invalid nameplate color");
    }
    const auto& cast = value_.at("cast");
    require(cast.is_object() && cast.size() <= 128, "Invalid cast registry");
    std::map<std::string, std::size_t> available;
    for (const auto& layer : scene.items) available.emplace(layer.id, layer.variants.size());
    std::set<std::string> claimed;
    for (const auto& [id, actor] : cast.items()) {
        fields(actor, {"name", "color", "layers", "expressions", "blink", "mouth"});
        const auto& layers = actor.at("layers");
        const auto& expressions = actor.at("expressions");
        require(key(id) && label(actor.at("name")) && colors.contains(actor.at("color").get<std::string>()) &&
                layers.is_array() && !layers.empty() && layers.size() <= 32 &&
                expressions.is_object() && !expressions.empty() && expressions.size() <= 128, "Invalid actor: " + id);
        for (const auto& item : layers) require(available.count(item) && claimed.insert(item).second,
                                                "Unknown or shared cast layer");
        for (const auto& [name, face] : expressions.items()) {
            require(key(name) && face.is_object() && !face.empty(), "Invalid expression");
            for (const auto& [item, variant] : face.items())
                require(std::find(layers.begin(), layers.end(), item) != layers.end() && variant.is_number_integer() &&
                        number(variant, 0, static_cast<double>(available.at(item))), "Unknown expression variant: " + item);
        }
        for (const auto* action : {"blink", "mouth"}) {
            if (!actor.contains(action)) continue;
            const auto& cycle = actor.at(action);
            fields(cycle, {"period", "expression", "closedFor"});
            require(expressions.contains(cycle.at("expression").get<std::string>()) &&
                    number(cycle.at("period"), .001, 86400), "Invalid cast action");
            if (std::string_view(action) == "blink")
                require(number(cycle.at("closedFor"), 0, cycle.at("period")), "Invalid blink length");
            else require(!cycle.contains("closedFor"), "Mouth uses a half cycle");
        }
    }
    castLayers_.assign(claimed.begin(), claimed.end());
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
