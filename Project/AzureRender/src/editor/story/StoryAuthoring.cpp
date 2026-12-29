#include "editor/story/StoryAuthoring.hpp"

#include "editor/EditorSession.hpp"
#include "editor/story/StorySourceSession.hpp"
#include "editor/story/StoryTimeline.hpp"
#include "editor/story/StoryLayout.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

Json& choice(Json& node, const Json& parameters) {
    const auto index = parameters.at("choice").get<std::size_t>();
    if (!node.contains("choices") || !node.at("choices").is_array() || index >= node.at("choices").size())
        throw std::invalid_argument("Unknown story choice");
    return node.at("choices").at(index);
}

Json& nodeById(Json& document, const std::string& id) {
    auto& nodes = document.at("nodes");
    const auto found = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.value("id", std::string{}) == id; });
    if (found == nodes.end()) throw std::invalid_argument("Unknown story node: " + id);
    return *found;
}

std::size_t nodeIndex(const Json& document, const std::string& id) {
    const auto& nodes = document.at("nodes");
    const auto found = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.value("id", std::string{}) == id; });
    if (found == nodes.end()) throw std::invalid_argument("Unknown story node: " + id);
    return static_cast<std::size_t>(std::distance(nodes.begin(), found));
}

void bumpRevision(Json& document) {
    document["revision"] = document.value("revision", 0u) + 1u;
}

void editHotspot(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    const auto action = parameters.at("action").get<std::string>();
    if (!document.contains("hotspots")) document["hotspots"] = Json::array();
    auto& rows = document.at("hotspots");
    const auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.at("id") == id; });
    if (action == "add") {
        if (it != rows.end() || parameters.contains("expected") || parameters.at("value").at("id") != id)
            throw std::invalid_argument("Expected a new hotspot with a unique identifier");
        rows.push_back(parameters.at("value"));
    } else {
        if (it == rows.end() || !parameters.contains("expected") || *it != parameters.at("expected"))
            throw std::invalid_argument("Hotspot changed while editing. Reload the selected region.");
        if (action == "remove") rows.erase(it);
        else if (action == "set" && parameters.at("value").at("id") == id) *it = parameters.at("value");
        else throw std::invalid_argument("Expected a hotspot update or deletion");
    }
    bumpRevision(document);
}

void insertNode(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    if (std::find_if(document.at("nodes").begin(), document.at("nodes").end(),
            [&](const auto& node) { return node.value("id", std::string{}) == id; }) != document.at("nodes").end())
        throw std::invalid_argument("Story node already exists: " + id);
    const auto& source = document.at("nodes").front();
    Json node = { {"id", id}, {"text", parameters.value("text", std::string{})},
                  {"duration", parameters.value("duration", 0.0)},
                  {"preset", parameters.value("preset", source.value("preset", std::string{}))} };
    if (parameters.contains("speakerActor")) node["speakerActor"] = parameters.at("speakerActor");
    else node["speaker"] = parameters.value("speaker", source.value("speaker", std::string("Narrator")));
    if (parameters.contains("theme")) node["theme"] = parameters.at("theme");
    if (parameters.contains("next")) node["next"] = parameters.at("next");
    if (parameters.contains("actors")) node["actors"] = parameters.at("actors");
    const auto after = parameters.value("after", std::string{});
    auto& nodes = document.at("nodes");
    if (after.empty()) nodes.push_back(std::move(node));
    else nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(nodeIndex(document, after) + 1), std::move(node));

    auto& chapters = document.at("chapters");
    Json* scene = nullptr;
    const auto chapterId = parameters.value("chapter", std::string{});
    const auto fragmentId = parameters.value("fragment", std::string{});
    if (!chapterId.empty() || !fragmentId.empty()) {
        for (auto& chapter : chapters) {
            if (!chapterId.empty() && chapter.at("id") != chapterId) continue;
            for (auto& candidate : chapter.at("scenes"))
                if (fragmentId.empty() || candidate.at("id") == fragmentId) { scene = &candidate; break; }
            if (scene) break;
        }
    }
    if (!scene && (!chapterId.empty() || !fragmentId.empty()))
        throw std::invalid_argument("Unknown chapter or scene for story insertion");
    if (!scene && !after.empty()) {
        for (auto& chapter : chapters) for (auto& candidate : chapter.at("scenes")) {
            const auto& members=candidate.at("nodes");
            if (std::find(members.begin(),members.end(),after)!=members.end()) scene=&candidate;
        }
    }
    if (!scene) scene = &chapters.front().at("scenes").front();
    auto& refs = (*scene)["nodes"];
    if (after.empty()) refs.push_back(id);
    else {
        const auto found = std::find(refs.begin(), refs.end(), after);
        if (found == refs.end()) refs.push_back(id);
        else refs.insert(found + 1, id);
    }
    bumpRevision(document);
}

void deleteNode(Json& document, const Json& parameters) {
    const auto id = parameters.at("node").get<std::string>();
    const auto index = nodeIndex(document, id);
    if (document.at("nodes").size() <= 1) throw std::invalid_argument("A story requires one node");
    const auto replacement = document.at("nodes").at(index == 0 ? 1 : index - 1).at("id").get<std::string>();
    for (auto& node : document.at("nodes")) {
        if (node.value("next", std::string{}) == id) node["next"] = replacement;
        if (node.contains("choices")) for (auto& item : node["choices"])
            if (item.value("next", std::string{}) == id) item["next"] = replacement;
    }
    document["nodes"].erase(document["nodes"].begin() + static_cast<std::ptrdiff_t>(index));
    for (auto& chapter : document.at("chapters")) for (auto& scene : chapter.at("scenes")) {
        auto& refs = scene["nodes"];
        refs.erase(std::remove(refs.begin(), refs.end(), id), refs.end());
    }
    if (document.value("start", std::string{}) == id) document["start"] = replacement;
    bumpRevision(document);
}

void reorderNode(Json& document, const Json& parameters) {
    const auto id = parameters.at("node").get<std::string>();
    const auto before = parameters.value("before", std::string{});
    if (!before.empty() && id == before) return;
    auto& nodes = document["nodes"];
    const auto from = nodeIndex(document, id);
    Json moved = nodes.at(from);
    nodes.erase(nodes.begin() + static_cast<std::ptrdiff_t>(from));
    std::size_t destination = nodes.size();
    if (!before.empty()) {
        const auto found = std::find_if(nodes.begin(), nodes.end(), [&](const auto& node) { return node.at("id") == before; });
        if (found == nodes.end()) throw std::invalid_argument("Unknown reorder target: " + before);
        destination = static_cast<std::size_t>(std::distance(nodes.begin(), found));
    }
    nodes.insert(nodes.begin() + static_cast<std::ptrdiff_t>(destination), std::move(moved));
    for (auto& chapter : document.at("chapters")) for (auto& scene : chapter.at("scenes")) {
        auto& refs = scene["nodes"];
        const auto found = std::find(refs.begin(), refs.end(), id);
        if (found == refs.end()) continue;
        refs.erase(found);
        if (before.empty()) refs.push_back(id);
        else {
            const auto target = std::find(refs.begin(), refs.end(), before);
            if (target == refs.end()) refs.push_back(id); else refs.insert(target, id);
        }
        break;
    }
    bumpRevision(document);
}

void bindDraft(Json& document, WorkbenchPresetService& workbench, EditorContext& context,
               const Json& parameters) {
    const auto name = parameters.at("draft").get<std::string>();
    const auto values = workbench.draftValues(context, name);
    Json rows = Json::array();
    const auto scalar = [&](const char* command, const char* key) {
        if (values.contains(key) && values.at(key).is_number()) rows.push_back({command, values.at(key)});
    };
    scalar("layeredLight", "layeredLight"); scalar("layeredWeather", "layeredWeather");
    scalar("layeredBlur", "layeredBlur"); scalar("exposure", "exposure");
    scalar("lutContribution", "lutContribution"); scalar("bloomStrength", "bloomStrength");
    scalar("bloomThreshold", "bloomThreshold"); scalar("bloomSoftKnee", "bloomSoftKnee");
    scalar("bloomScatter", "bloomScatter"); scalar("lensRain", "lensRain");
    scalar("lensRipple", "lensRipple"); scalar("lensRadius", "lensRadius");
    if (values.contains("lensWeatherFirst") && values.at("lensWeatherFirst").is_boolean())
        rows.push_back({"lensWeatherFirst", values.at("lensWeatherFirst")});
    if (rows.empty()) throw std::invalid_argument("Workbench draft has no Story-compatible controls");
    const auto presetName = parameters.value("preset", name);
    document["presets"][presetName] = std::move(rows);
    nodeById(document, parameters.at("node").get<std::string>())["preset"] = presetName;
    bumpRevision(document);
}

void castAdd(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    if (document.at("cast").contains(id)) throw std::invalid_argument("Cast actor already exists: " + id);
    document["cast"][id] = parameters.at("actor");
    bumpRevision(document);
}

void castPatch(Json& document, const Json& parameters) {
    auto& cast = document.at("cast");
    const auto id = parameters.at("id").get<std::string>();
    if (!cast.contains(id)) throw std::invalid_argument("Unknown cast actor: " + id);
    const auto field = parameters.at("field").get<std::string>();
    if (field != "name" && field != "color" && field != "expressions" && field != "blink" && field != "mouth" && field != "layers")
        throw std::invalid_argument("Unknown cast field: " + field);
    cast[id][field] = parameters.at("value");
    bumpRevision(document);
}

void castDelete(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    if (!document.at("cast").contains(id)) throw std::invalid_argument("Unknown cast actor: " + id);
    for (const auto& node : document.at("nodes")) {
        if (node.value("speakerActor", std::string{}) == id) throw std::invalid_argument("Cast actor is still used as a speaker");
        for (const auto& actor : node.value("actors", Json::array()))
            if (actor.value("actor", std::string{}) == id) throw std::invalid_argument("Cast actor is still placed in a node");
    }
    document["cast"].erase(id);
    bumpRevision(document);
}

void variableSet(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    const auto& value = parameters.at("value");
    if (!value.is_boolean() && !value.is_number() && !value.is_string()) throw std::invalid_argument("Story variable initial value must be scalar");
    document["variables"][id] = value;
    bumpRevision(document);
}

void variableRemove(Json& document, const Json& parameters) {
    const auto id = parameters.at("id").get<std::string>();
    if (!document.value("variables", Json::object()).contains(id)) throw std::invalid_argument("Unknown story variable: " + id);
    for (const auto& node : document.at("nodes")) {
        for (const auto* field : {"set", "when"}) if (node.contains(field) && node.at(field).contains(id))
            throw std::invalid_argument("Story variable is still referenced");
        for (const auto& choice : node.value("choices", Json::array()))
            for (const auto* field : {"set", "when"}) if (choice.contains(field) && choice.at(field).contains(id))
                throw std::invalid_argument("Story variable is still referenced");
    }
    for (const auto& row : document.value("hotspots", Json::array()))
        for (const auto* field : {"set", "when"}) if (row.contains(field) && row.at(field).contains(id))
            throw std::invalid_argument("Story variable is still used in an exploration hotspot");
    document["variables"].erase(id);
    bumpRevision(document);
}

void skinPatch(Json& document, const Json& parameters) {
    const auto field = parameters.at("field").get<std::string>();
    if (field == "theme") {
        if (!parameters.at("value").is_string()) throw std::invalid_argument("Skin theme requires a string");
        document["skin"][field] = parameters.at("value");
    } else if (field == "layout") {
        if (!parameters.at("value").is_object()) throw std::invalid_argument("Skin layout requires an object");
        document["skin"][field] = parameters.at("value");
        return; // Layout edits preserve the save revision.
    } else if (field == "colors") {
        if (!parameters.at("value").is_object()) throw std::invalid_argument("Skin colors require an object");
        document["skin"][field] = parameters.at("value");
    } else throw std::invalid_argument("Unknown skin field: " + field);
    bumpRevision(document);
}

void patch(Json& document, const Json& parameters) {
    const auto id = parameters.at("node").get<std::string>();
    auto& nodes = document.at("nodes");
    const auto found = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.value("id", std::string{}) == id; });
    if (found == nodes.end()) throw std::invalid_argument("Unknown story node: " + id);
    auto& node = *found;
    const auto field = parameters.at("field").get<std::string>();
    const auto& value = parameters.at("value");
    if (field == "ending") {
        if (!value.is_boolean()) throw std::invalid_argument("Expected an ending flag");
        if (value.get<bool>()) node["ending"] = true;
        else node.erase("ending");
        return;
    }
    if (field == "text" || field == "speaker" || field == "speakerActor" || field == "preset" || field == "theme" || field == "next") {
        if (!value.is_string()) throw std::invalid_argument("Story text fields require a string");
        if (field == "next" && value == "") node.erase("next");
        else if (field == "speaker") { node["speaker"] = value; node.erase("speakerActor"); }
        else if (field == "speakerActor") { node["speakerActor"] = value; node.erase("speaker"); }
        else node[field] = value;
        return;
    }
    if (field == "expression") {
        if (!value.is_string() || !node.contains("actors") || !node.at("actors").is_array() || node.at("actors").empty())
            throw std::invalid_argument("Expression editing requires an actor placement");
        auto& actors = node.at("actors");
        const auto actor = parameters.value("actor", actors.front().value("actor", std::string{}));
        const auto placed = std::find_if(actors.begin(), actors.end(),
            [&](const auto& item) { return item.value("actor", std::string{}) == actor; });
        if (placed == actors.end()) throw std::invalid_argument("Unknown actor placement");
        (*placed)["expression"] = value;
        return;
    }
    if (field == "transition") {
        if (!value.is_number() || !std::isfinite(value.get<double>()) || value.get<double>() < 0 || value.get<double>() > 86400)
            throw std::invalid_argument("Transition must be between 0 and 86400 seconds");
        node[field] = value;
        return;
    }
    if (field == "choiceText" || field == "choiceNext" || field == "choiceLink" || field == "choiceWhen" || field == "choiceSet") {
        auto& selected = choice(node, parameters);
        if (field == "choiceText") {
            if (!value.is_string()) throw std::invalid_argument("Choice text requires a string");
            selected["text"] = value;
        } else if (field == "choiceNext" || field == "choiceLink") {
            if (!value.is_string() || value.get<std::string>().empty()) throw std::invalid_argument("Choice target requires a string");
            selected[field == "choiceNext" ? "next" : "link"] = value;
            selected.erase(field == "choiceNext" ? "link" : "next");
        } else {
            if (!value.is_object()) throw std::invalid_argument("Choice conditions require an object");
            selected[field == "choiceWhen" ? "when" : "set"] = value;
        }
        return;
    }
    if (field == "choiceAdd") {
        if (!node.contains("choices")) node["choices"] = Json::array();
        if (node.at("choices").size() >= document.value("choiceSlots", 512u))
            throw std::invalid_argument("Story choice slots are full");
        if (!value.is_object() || !value.contains("text") || !value.at("text").is_string())
            throw std::invalid_argument("Choice requires text");
        auto added = value;
        if (!added.contains("id") && document.value("storyVersion", 1)==2) {
            const auto& existing = node.at("choices");
            auto number = existing.size()+1;
            std::string key;
            do {
                key = "option-" + std::to_string(number++);
            } while (std::any_of(existing.begin(), existing.end(),
                [&](const auto& entry) { return entry.value("id","")==key; }));
            added["id"] = key;
        }
        node["choices"].push_back(std::move(added));
        return;
    }
    if (field == "choiceRemove") {
        const auto index = parameters.at("choice").get<std::size_t>();
        if (!node.contains("choices") || index >= node.at("choices").size()) throw std::invalid_argument("Unknown story choice");
        auto& rows = node.at("choices");
        // Freeze legacy ordinal keys before shifting any row with a translation.
        if (document.contains("localization"))
            for (std::size_t i=0; i<rows.size(); ++i)
                if (!rows[i].contains("id")) rows[i]["id"] = std::to_string(i+1);
        rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(index));
        return;
    }
    if (field == "pose") {
        const auto actor = parameters.at("actor").get<std::string>();
        if (!node.contains("actors") || !node.at("actors").is_array()) throw std::invalid_argument("Node has no actor placements");
        const auto placed = std::find_if(node["actors"].begin(), node["actors"].end(), [&](const auto& item) { return item.value("actor", "") == actor; });
        if (placed == node["actors"].end()) throw std::invalid_argument("Unknown actor placement");
        if (value.contains("offset")) (*placed)["offset"] = value.at("offset");
        if (value.contains("scale")) (*placed)["scale"] = value.at("scale");
        if (value.contains("opacity")) (*placed)["opacity"] = value.at("opacity");
        return;
    }
    if (field == "audioCue") {
        if (!value.is_object() || !value.value("entity", Json()).is_string() || value.value("entity", "").empty())
            throw std::invalid_argument("Audio cue requires an entity");
        const auto volume = value.value("volume", 1.0);
        const auto fade = value.value("fadeSeconds", 0.0);
        if (!std::isfinite(volume) || volume < 0 || volume > 1 || !std::isfinite(fade) || fade < 0 || fade > 10)
            throw std::invalid_argument("Audio cue values are outside their ranges");
        if (!node.contains("audio")) node["audio"] = Json::array();
        auto& cues = node["audio"];
        const auto found = std::find_if(cues.begin(), cues.end(), [&](const auto& item) { return item.value("entity", "") == value.at("entity"); });
        Json cue = {{"entity", value.at("entity")}, {"volume", volume}, {"fadeSeconds", fade}};
        if (found == cues.end()) cues.insert(cues.begin(), std::move(cue));
        else {
            if (found->contains("start")) cue["start"] = found->at("start");
            *found = std::move(cue);
        }
        return;
    }
    if (field == "audioRemove") {
        if (!node.contains("audio") || !node["audio"].is_array()) return;
        const auto entity = value.get<std::string>();
        auto& cues = node["audio"];
        cues.erase(std::remove_if(cues.begin(), cues.end(), [&](const auto& item) { return item.value("entity", "") == entity; }), cues.end());
        return;
    }
    throw std::invalid_argument("Unknown Story writing field: " + field);
}

} // namespace

Json patchNode(EditorSession& session, const Json& parameters) {
    auto& source = session.storySource();
    auto candidate = source.document();
    const auto operation = parameters.value("operation", std::string("patch"));
    if (operation == "insert") {
        try { insertNode(candidate, parameters); }
        catch (const std::exception& error) { throw std::invalid_argument(std::string("Story insert: ") + error.what()); }
    }
    else if (operation == "style") StoryLayout::style(candidate,parameters);
    else if (operation == "layout") StoryLayout::edit(candidate,parameters);
    else if (operation == "hotspot") editHotspot(candidate, parameters);
    else if (operation == "timeline") {
        auto& node = nodeById(candidate, parameters.at("node").get<std::string>());
        editTimeline(node, parameters);
    }
    else if (operation == "delete") deleteNode(candidate, parameters);
    else if (operation == "reorder") reorderNode(candidate, parameters);
    else if (operation == "bind-draft") bindDraft(candidate, session.workbenchPresets(), session.context(), parameters);
    else if (operation == "cast-add") castAdd(candidate, parameters);
    else if (operation == "cast-patch") castPatch(candidate, parameters);
    else if (operation == "cast-delete") castDelete(candidate, parameters);
    else if (operation == "variable-set") variableSet(candidate, parameters);
    else if (operation == "variable-remove") variableRemove(candidate, parameters);
    else if (operation == "skin-patch") skinPatch(candidate, parameters);
    else patch(candidate, parameters);
    const auto revision = candidate.value("revision", 0);
    source.write(std::move(candidate));
    return {{"node", parameters.value("node", parameters.value("id", ""))},
            {"operation", operation}, {"field", parameters.value("field", "")}, {"revision", revision}};
}
} // namespace azurerender::story
