#include "LayeredStory.hpp"
#include "plugins/narrative/document/StoryDocument.hpp"
#include "plugins/narrative/document/StoryRules.hpp"

#include <filesystem>
#include <set>
#include <string_view>

namespace azurerender::story {
namespace {
using namespace rules;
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


void playerRules(const Json& s, int version) {
    if (version == 2) {
        fields(s, {"storyVersion", "id", "revision", "start", "nodes", "presets", "chapters", "cast", "skin",
                   "links", "gallery", "hotspots", "saveSlot", "globalSlot", "saveSlots", "defaultSaveSlot", "backlogLimit",
                   "variables", "variableTypes", "charactersPerSecond", "choiceSlots", "messages", "preview", "player", "localization"});
        if (s.contains("localization")) {
            require(s.contains("player"), "Switchable languages require a player");
            validateLanguages(s.at("localization"));
        }
    } else require(!s.contains("cast") && !s.contains("skin") && !s.contains("links") && !s.contains("chapters"),
                   "Cast, outline, skins and links require Story Document v2");
    const bool playable = version == 2 || s.contains("start") || s.contains("revision") || s.contains("id");
    if (playable) {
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
    if (s.contains("messages")) {
        const auto& messages = s.at("messages");
        fields(messages, {"saved", "loaded", "saveFailed", "loadFailed", "audioUnavailable", "ending", "linkFailed",
                          "saveConfirm", "skipReadOn", "skipReadOff", "globalSaveFailed"});
        for (const auto& msg : messages) require(label(msg,1024,true), "Invalid story message");
    }
}

void galleryRules(const StoryDocument& doc) {
    const auto& s=doc.value();
    if (s.contains("links")) {
        require(s.at("links").is_object() && s.at("links").size() <= 64, "Invalid link table");
        for (const auto& [id, route] : s.at("links").items()) {
            fields(route, {"level", "returnLevel", "resume"});
            require(key(id) && level(route.at("level")) && level(route.at("returnLevel")) &&
                    doc.contains(route.at("resume")), "Invalid activity route: " + id);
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
                if (single) require(doc.contains(entry.at("node")), "Unknown gallery node");
                else {
                    const auto& list=entry.at("sequence");
                    require(s.contains("player") && list.is_array() && !list.empty() && list.size()<=512,
                            "Expected a gallery sequence with 1 to 512 lines");
                    for (const auto& line : list)
                        require(line.is_string() && doc.contains(line), "Unknown gallery sequence node");
                }
            } else require(!sequence, "Only a gallery scene can specify a sequence");
            require(key(entry.at("id").get<std::string>()) && entries.insert(entry.at("id").get<std::string>()).second &&
                    (entry.at("type") == "cg" ||
                     (entry.at("type") == "bgm" && (!s.contains("player") || label(entry.at("entity")))) ||
                     entry.at("type") == "scene") &&
                    label(entry.at("asset"), 1024) && number(entry.value("volume", 1.), 0, 1) &&
                    (!entry.contains("title") || label(entry.at("title"), 256, true)) &&
                    (!entry.contains("unlock") || doc.contains(entry.at("unlock"))), "Invalid gallery entry");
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
                    doc.contains(hotspot.at("node")) && (!hotspot.contains("source") || doc.contains(hotspot.at("source"))),
                    "Invalid exploration hotspot");
            if (hotspot.contains("label")) require(label(hotspot.at("label"), 256, true), "Invalid hotspot label");
            if (hotspot.contains("when")) checkValues(hotspot.at("when"), s.value("variables", Json::object()), true);
            if (hotspot.contains("set")) checkValues(hotspot.at("set"), s.value("variables", Json::object()));
        }
    }
}

void lineRules(const Json& s, const Json& line, int version, bool playable) {
    if (version == 2)
        fields(line, {"id", "preset", "speaker", "speakerActor", "text", "duration", "transition", "transitionEffect", "actors",
                      "theme", "next", "link", "choices", "set", "audio", "tracks", "timeline", "blink", "mouth", "movie", "ending",
                      "input", "cues"});
    else require(!line.contains("command") && !line.contains("cues") &&
                 !line.contains("timeline") && !line.contains("actors") && !line.contains("speakerActor") && !line.contains("theme"),
                 "Cast and themes require Story Document v2");
    if (line.contains("movie")) {
        require(s.contains("player"), "Movie needs a player");
        validateMovie(line.at("movie"));
    }
    if (playable) require(line.contains("speaker") != line.contains("speakerActor"), "Expected one speaker field");
    require(number(line.value("transition",0.),0,86400), "Invalid transition");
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
}
} // namespace

void LayeredProjection::validatePresentation(const StoryDocument& document) {
    const auto& s=document.value();
    const auto version=s.value("storyVersion",1);
    playerRules(s,version);
    galleryRules(document);
    const bool playable=version==2 || s.contains("start") || s.contains("revision") || s.contains("id");
    for (const auto& line : s.at("nodes"))
        if (version!=2 || !line.contains("command")) lineRules(s,line,version,playable);
}
} // namespace azurerender::story
