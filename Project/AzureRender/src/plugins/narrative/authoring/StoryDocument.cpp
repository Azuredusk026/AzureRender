#include "plugins/narrative/authoring/StoryDocument.hpp"
#include "plugins/narrative/authoring/StoryLayout.hpp"
#include "assets/Layered2DProjection.hpp"
#include "plugins/narrative/authoring/StoryTimeline.hpp"

#include "runtime/LuaDataset.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "narrative/CommandValidation.hpp"
#include "runtime/UiCaption.hpp"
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

bool mountedFile(const std::string& path, const char* extension) {
    const auto split = path.find(":/");
    return split != std::string::npos && key(path.substr(0, split)) && path.size() <= 1024 &&
        path.find_first_of(":\\", split+2) == std::string::npos && path.find("..") == std::string::npos &&
        path.find('\0') == std::string::npos && std::filesystem::u8path(path).extension() == extension;
}

bool level(const std::string& path) { return mountedFile(path, ".azurelevel"); }

void validateMovie(const Json& movie) {
    fields(movie, {"asset", "entity", "volume", "skippable"});
    require(mountedFile(movie.at("asset").get<std::string>(), ".mp4") &&
            (!movie.contains("entity") || label(movie.at("entity"))) && number(movie.value("volume",1.),0,1) &&
            (!movie.contains("skippable") || movie.at("skippable").is_boolean()), "Invalid movie");
}

void validateLanguages(const Json& config) {
    fields(config, {"source","languages","labels","phrases"});
    const auto& languages = config.at("languages");
    const auto source = config.at("source").get<std::string>();
    require(languages.is_array() && !languages.empty() && languages.size() <= 32, "Invalid language list");
    std::set<std::string> ids;
    for (const auto& locale : languages) {
        fields(locale, {"id","name","table"});
        const auto id = locale.at("id").get<std::string>();
        require(key(id) && ids.insert(id).second && label(locale.at("name"),128) &&
                (id==source || key(locale.at("table").get<std::string>())), "Invalid or duplicate language");
    }
    require(ids.count(source)>0, "Missing source language");
    for (const auto* section : {"labels","phrases"}) {
        if (!config.contains(section)) continue;
        const auto& values=config.at(section);
        require(values.is_object() && values.size()<=512, "Invalid language dictionary");
        for (const auto& [id,value] : values.items())
            require(key(id) && label(value,1024,true), "Invalid language string");
    }
}

double duration(const Json& line, double textEnd) {
    if (line.contains("command")) return 0;
    double result = std::max({line.at("duration").get<double>(), line.value("transition", 0.), textEnd});
    if (line.contains("audio"))
        for (const auto& cue : line.at("audio"))
            result = std::max(result, cue.value("start",0.) + cue.value("duration",0.));
    if (line.contains("transitionEffect")) {
        const auto& fx = line.at("transitionEffect");
        result = std::max(result, fx.value("start", 0.) + fx.value("duration", line.value("transition", 0.)));
    }
    if (line.contains("tracks"))
        for (const auto& t : line.at("tracks")) result = std::max(result, t.at("end").get<double>());
    return std::min(86400., std::max(result, lastTimelineKey(line)));
}

void checkValues(const Json& values, const Json& variables, bool condition = false) {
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

StoryDocument::StoryDocument(Json value, const Layered2DScene& scene, Catalog catalog)
    : value_(std::move(value)),
      catalog_(catalog ? std::move(catalog) : std::make_shared<const narrative::NarrativeCommandRegistry>()) {
    const auto& s = value_;
    const int version = s.value("storyVersion", 1);
    require((version == 1 || version == 2) &&
            (!s.contains("storyVersion") || (s.at("storyVersion").is_number_integer() && s.at("storyVersion") == version)),
            "Unsupported Story Document version");
    if (version == 2) {
        fields(s, {"storyVersion", "id", "revision", "start", "nodes", "presets", "chapters", "cast", "skin",
                   "links", "gallery", "hotspots", "saveSlot", "globalSlot", "saveSlots", "defaultSaveSlot", "backlogLimit",
                   "variables", "charactersPerSecond", "choiceSlots", "messages", "preview", "player", "localization"});
        if (s.contains("localization")) {
            require(s.contains("player"), "Switchable languages require a player");
            validateLanguages(s.at("localization"));
        }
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
        if (s.contains("player")) {
            const auto& player = s.at("player");
            fields(player, {"title", "subtitle", "pageSize", "blip", "richText", "trailer"});
            if (player.contains("trailer")) validateMovie(player.at("trailer"));
            if (player.contains("richText")) require(player.at("richText").is_boolean(), "Invalid rich text switch");
            if (player.contains("blip")) {
                const auto& blip = player.at("blip");
                fields(blip, {"entity", "volume", "interval"});
                require(label(blip.at("entity")) && number(blip.value("volume", .25), 0, 1) &&
                        number(blip.value("interval", .06), .025, 1), "Invalid typewriter sound");
            }
            require(version == 2 && slot.size() <= 57 && label(player.at("title"),256)
                && (!player.contains("subtitle") || label(player.at("subtitle"),256,true))
                && (!player.contains("pageSize") || (player.at("pageSize").is_number_integer()
                    && number(player.at("pageSize"),1,6))), "Invalid player settings");
        }
        if (s.contains("globalSlot")) {
            const auto global = s.at("globalSlot").get<std::string>();
            require(key(global) && global.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") == std::string::npos, "Invalid global save slot");
        }
        if (s.contains("saveSlots")) require(s.at("saveSlots").is_number_integer() && number(s.at("saveSlots"), 1, 96), "Invalid save slot count");
        if (s.contains("defaultSaveSlot")) require(s.at("defaultSaveSlot").is_number_integer() && number(s.at("defaultSaveSlot"), 1, s.value("saveSlots",4)), "Invalid default save slot");
        if (s.contains("backlogLimit")) require(s.at("backlogLimit").is_number_integer() && number(s.at("backlogLimit"), 1, 512), "Invalid backlog limit");
    }
    if (s.contains("variables")) {
        const auto& vars = s.at("variables");
        require(vars.size() <= 256, "Too many story variables");
        for (const auto& item : vars.items()) require(key(item.key()), "Invalid variable name");
        checkValues(vars, vars);
    }
    if (s.contains("messages")) {
        const auto& messages = s.at("messages");
        fields(messages, {"saved", "loaded", "saveFailed", "loadFailed", "audioUnavailable", "ending", "linkFailed",
                          "saveConfirm", "skipReadOn", "skipReadOff", "globalSaveFailed"});
        for (const auto& msg : messages) require(label(msg,1024,true), "Invalid story message");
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
    require(lines.is_array() && !lines.empty() && lines.size() <= 4096 && s.at("presets").is_object(),
            "Expected story nodes and visual presets");
    for (const auto& [name, rows] : s.at("presets").items()) {
        require(label(name) && rows.is_array() && !rows.empty() && rows.size() < 320, "Invalid visual preset");
        Layered2DState scratch;
        if (std::any_of(rows.begin(),rows.end(),[](const auto& row){return row.is_array() && !row.empty() && row[0]=="frame";}))
            throw std::invalid_argument("The layout owns the cast frame");
        applyLayered2DCommands(scene, scratch, rows);
        require(!scratch.seconds && !scratch.transition && rows.back().at(0) != "regions",
                "Time, UI regions and transitions are reserved for the story sampler");
    }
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
    if (s.contains("links")) {
        require(s.at("links").is_object() && s.at("links").size() <= 64, "Invalid link table");
        for (const auto& [id, route] : s.at("links").items()) {
            fields(route, {"level", "returnLevel", "resume"});
            require(key(id) && level(route.at("level")) && level(route.at("returnLevel")) &&
                    contains(route.at("resume")), "Invalid activity route: " + id);
        }
    }
    if (s.contains("gallery")) {
        const auto& gallery = s.at("gallery");
        require(gallery.is_array() && gallery.size() <= 512, "Invalid gallery");
        std::set<std::string> entries;
        for (const auto& entry : gallery) {
            fields(entry, {"id", "type", "asset", "title", "unlock", "node", "sequence", "entity", "volume"});
            const bool single=entry.contains("node");
            const bool sequence=entry.contains("sequence");
            if (entry.at("type")=="scene") {
                require(single!=sequence, "A gallery scene needs a node or an ordered sequence");
                if (single) require(contains(entry.at("node")), "Unknown gallery node");
                else {
                    const auto& list=entry.at("sequence");
                    require(s.contains("player") && list.is_array() && !list.empty() && list.size()<=512,
                            "Expected a gallery sequence with 1 to 512 lines");
                    for (const auto& line : list)
                        require(line.is_string() && contains(line), "Unknown gallery sequence node");
                }
            } else require(!sequence, "Only a gallery scene can specify a sequence");
            require(key(entry.at("id").get<std::string>()) && entries.insert(entry.at("id").get<std::string>()).second &&
                    (entry.at("type") == "cg" ||
                     (entry.at("type") == "bgm" && (!s.contains("player") || label(entry.at("entity")))) ||
                     entry.at("type") == "scene") &&
                    label(entry.at("asset"), 1024) && number(entry.value("volume", 1.), 0, 1) &&
                    (!entry.contains("title") || label(entry.at("title"), 256, true)) &&
                    (!entry.contains("unlock") || contains(entry.at("unlock"))), "Invalid gallery entry");
        }
    }
    if (s.contains("hotspots")) {
        const auto& hotspots = s.at("hotspots");
        require(hotspots.is_array() && hotspots.size() <= 256, "Invalid exploration hotspots");
        std::set<std::string> ids;
        for (const auto& hotspot : hotspots) {
            fields(hotspot, {"id", "rect", "node", "label", "source", "layer", "when", "set"});
            const auto& rect = hotspot.at("rect");
            require(key(hotspot.at("id").get<std::string>()) && ids.insert(hotspot.at("id").get<std::string>()).second &&
                    rect.is_array() && rect.size() == 4 && std::all_of(rect.begin(), rect.end(), [](const auto& v) { return number(v, -100000, 100000); }) &&
                    Layered2DProjection::valid(rect.get<Layered2DProjection::Rect>(), scene.size) &&
                    contains(hotspot.at("node")) && (!hotspot.contains("source") || contains(hotspot.at("source"))),
                    "Invalid exploration hotspot");
            if (hotspot.contains("layer"))
                require(std::any_of(scene.items.begin(), scene.items.end(), [&](const auto& layer) {
                    return layer.id == hotspot.at("layer");
                }), "Unknown exploration layer");
            if (hotspot.contains("label")) require(label(hotspot.at("label"), 256, true), "Invalid hotspot label");
            if (hotspot.contains("when")) checkValues(hotspot.at("when"), s.value("variables", Json::object()), true);
            if (hotspot.contains("set")) checkValues(hotspot.at("set"), s.value("variables", Json::object()));
        }
    }
    for (const auto& line : lines) {
        if (version == 2 && line.contains("command")) {
            fields(line,{"id","command"});
            textEnds_.push_back(0);
            continue;
        }
        if (version == 2)
            fields(line, {"id", "preset", "speaker", "speakerActor", "text", "duration", "transition", "transitionEffect", "actors",
                          "theme", "next", "link", "choices", "set", "audio", "tracks", "timeline", "blink", "mouth", "movie", "ending",
                          "input", "cues"});
        else require(!line.contains("command") && !line.contains("cues") &&
                     !line.contains("timeline") && !line.contains("actors") && !line.contains("speakerActor") && !line.contains("theme"),
                     "Cast and themes require Story Document v2");
        if (line.contains("ending"))
            require(line.at("ending").is_boolean() &&
                    (!line.at("ending").get<bool>() || (!line.contains("next") && !line.contains("link") &&
                     (!line.contains("choices") || line.at("choices").empty()))), "Ending must have no forward route");
        if (line.contains("movie")) {
            require(s.contains("player"), "Movie needs a player");
            validateMovie(line.at("movie"));
        }
        if (rich && line.contains("choices"))
            for (const auto& choice : line.at("choices")) UiCaption(choice.at("text").get<std::string>(), captionFields);
        if (playable) require(line.contains("speaker") != line.contains("speakerActor"), "Expected one speaker field");
        if (line.contains("speaker")) require(label(line.at("speaker"), 256, true), "Invalid speaker");
        if (line.contains("speakerActor")) require(s.at("cast").contains(line.at("speakerActor").get<std::string>()),
                                                   "Unknown speaker");
        require(label(line.at("text"), 65536, true) && number(line.at("duration"), 0, 86400) &&
                number(line.value("transition", 0.), 0, 86400), "Invalid line or duration");
        if (line.contains("transitionEffect")) {
            const auto& effect = line.at("transitionEffect");
            fields(effect, {"kind", "start", "duration", "rule", "amount", "softness"});
            const auto mode = Layered2DTransition::parse(effect.at("kind").get<std::string>());
            const auto rule = effect.value("rule", "");
            const auto length = effect.value("duration", line.value("transition", 0.));
            require(number(length, 0, 86400) && number(effect.value("start", 0.), 0, 86400 - length) &&
                    number(effect.value("amount", 1.), 0, 1) && number(effect.value("softness", .06), .001, .5),
                    "Invalid transition timing or intensity");
            require(rule.empty() ? mode != Layered2DTransition::Mode::Wipe :
                    std::find(scene.rules.begin(), scene.rules.end(), rule) != scene.rules.end(),
                    "Wipe textures must be declared in the 2D scene");
        }
        if (line.contains("theme")) {
            const auto& themes = s.at("skin").at("themes");
            require(std::find(themes.begin(), themes.end(), line.at("theme")) != themes.end(), "Unknown theme");
        }
        if (line.contains("audio")) {
            const auto& cues = line.at("audio");
            require(cues.is_array() && cues.size() <= 64, "Invalid sound cues");
            double last = -1;
            std::set<std::string> sources;
            for (const auto& cue : cues) {
                fields(cue, {"entity", "volume", "fadeSeconds", "start", "channel", "duration"});
                const auto channel = cue.value("channel", "se");
                require(channel == "voice" || channel == "se" || channel == "bgm", "Unknown audio channel");
                const double at = cue.value("start", 0.);
                if (cue.contains("duration")) require(number(cue.at("duration"), .001, 86400-at), "Invalid cue duration");
                if (at > last) sources.clear();
                require(number(at, 0, 86400) && at >= last && label(cue.at("entity")) &&
                        sources.insert(cue.at("entity")).second && number(cue.at("volume"), 0, 1) &&
                        number(cue.value("fadeSeconds", 0.), 0, 10), "Invalid, unordered or repeated audio cue");
                last = at;
            }
        }
        checkBranches(s, line, index_);
        validateTimeline(s, line);
        const auto& text = line.at("text").get_ref<const std::string&>();
        if (rich) textEnds_.push_back(UiCaption(text,captionFields).duration(speed));
        else {
            const auto glyphs = std::count_if(text.begin(), text.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; });
            textEnds_.push_back(static_cast<double>(glyphs)/speed);
        }
        validateNode(scene, line);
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
}

void StoryDocument::validateCast(const Layered2DScene& scene) {
    const auto& skin = value_.at("skin");
    fields(skin, {"root", "ui", "themes", "theme", "colors", "layout"});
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
    if (skin.contains("layout")) {
        const auto& layout = skin.at("layout");
        fields(layout, {"dialogMargin", "nameplateMargin", "choiceMargin", "fontScale", "panelOpacity",
                        "boxes", "targets", "actorReference"});
        const StoryLayout checked(value_);
        for (const auto* keyName : {"dialogMargin", "nameplateMargin", "choiceMargin"})
            if (layout.contains(keyName)) {
                const auto& margin = layout.at(keyName);
                require(margin.is_array() && margin.size() == 4 &&
                        std::all_of(margin.begin(), margin.end(), [](const auto& v) { return number(v, -2048, 2048); }),
                        "Invalid skin margin");
            }
        if (layout.contains("fontScale")) require(number(layout.at("fontScale"), .25, 4), "Invalid skin font scale");
        if (layout.contains("panelOpacity")) require(number(layout.at("panelOpacity"), 0, 1), "Invalid skin opacity");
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
            require(expressions.contains(cycle.at("expression").get<std::string>()), "Unknown cast expression");
            if (std::string_view(action) == "blink") {
                fields(cycle, {"period", "expression", "closedFor"});
                require(number(cycle.at("period"), .001, 86400) &&
                        number(cycle.at("closedFor"), 0, cycle.at("period")), "Invalid blink length");
            } else {
                fields(cycle, {"period", "expression", "threshold", "peak", "peakExpression"});
                const double threshold = cycle.value("threshold", .018);
                require((!cycle.contains("period") || number(cycle.at("period"), .001, 86400)) &&
                        number(threshold, .0001, 1) && cycle.contains("peak") == cycle.contains("peakExpression"),
                        "Invalid speech gate");
                if (cycle.contains("peak"))
                    require(number(cycle.at("peak"), .0001, 1) && cycle.at("peak") > threshold &&
                            expressions.contains(cycle.at("peakExpression").get<std::string>()), "Invalid speech peak");
            }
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
