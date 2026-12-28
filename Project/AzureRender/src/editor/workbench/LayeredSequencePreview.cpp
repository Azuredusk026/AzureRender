#include "editor/workbench/LayeredSequencePreview.hpp"

#include "editor/EditorContext.hpp"
#include "editor/story/StoryTimeline.hpp"
#include "runtime/Layered2DCommands.hpp"
#include "runtime/LuaDataset.hpp"
#include "runtime/LuaLibrarySet.hpp"

#include <algorithm>
#include <fstream>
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
                // Play releases the preview scene. Stop binds a new scene object
                // to the same document. Resample only an unchanged script.
                const bool sameStory = story_ && value == story_->value();
                if (sameStory && scene_ == scene) return;
                const auto saved = sameStory ? cursor_ : Cursor{};
                load(std::move(scene), std::move(value));
                if (!saved.id.empty()) seek(saved);
                return;
            }
        }
        *this = {};
    } catch (const std::exception& e) {
        *this = {};
        error_ = e.what();
    }
}

void LayeredSequencePreview::load(std::shared_ptr<const Layered2DScene> scene, Json value) {
    if (!scene) throw std::invalid_argument("Expected a layered sequence");
    auto document = std::make_shared<const story::StoryDocument>(std::move(value), *scene);
    *this = {};
    scene_ = std::move(scene);
    story_ = std::move(document);
}

void LayeredSequencePreview::reload(Json value) {
    if (!scene_) throw std::invalid_argument("No layered sequence is bound");
    // Validate the replacement and resample the active branch off to the side.
    // A rejected drag must leave the last good frame and its cursor intact.
    LayeredSequencePreview next;
    next.load(scene_, std::move(value));
    if (!cursor_.id.empty() && next.story_->contains(cursor_.id)) {
        auto saved = cursor_;
        if (!saved.origin.empty() && !next.story_->contains(saved.origin)) {
            saved.origin.clear();
            saved.originTime = -1;
        }
        next.seek(saved);
    }
    *this = std::move(next);
}

void LayeredSequencePreview::seek(const Cursor& position) {
    if (position.id.empty()) { cursor_ = {}; frame_.reset(); return; }
    if (!story_) throw std::invalid_argument("No layered sequence is bound");
    const auto& line = story_->node(position.id);
    auto effect = line.value("transitionEffect", Json::object());
    if (!position.mode.empty()) {
        if (position.mode != "off") Layered2DTransition::parse(position.mode);
        effect["kind"] = position.mode;
        if (!effect.contains("duration") && line.value("transition", 0.) == 0) effect["duration"] = 1.;
    }
    if (!position.rule.empty()) effect["rule"] = position.rule;
    if (effect.value("kind", "") == "wipe" && effect.value("rule", "").empty()) {
        if (scene_->rules.empty()) throw std::invalid_argument("Declare a rule texture before previewing a wipe");
        effect["rule"] = scene_->rules.front();
    }
    if (effect.contains("rule") && effect.at("rule") != "" &&
        std::find(scene_->rules.begin(), scene_->rules.end(), effect.at("rule").get<std::string>()) == scene_->rules.end())
        throw std::invalid_argument("Unknown preview rule");
    const auto target = std::find_if(nodes().begin(), nodes().end(),
        [&](const auto& n) { return n.id == position.id; });
    auto before = nodes().end();
    if (!position.origin.empty()) {
        before = std::find_if(nodes().begin(), nodes().end(), [&](const auto& n) { return n.id == position.origin; });
        if (before == nodes().end()) throw std::invalid_argument("Unknown incoming branch");
    } else if (!effect.empty() && target != nodes().begin() && target != nodes().end()) {
        before = std::prev(target);
    }
    // Always resample both nodes. The order in which the user scrubs is immaterial.
    auto next = std::make_shared<Layered2DState>();
    const auto rows = before == nodes().end() ? story_->sample(position.id, position.seconds) :
        story_->sampleFrom(position.id, position.seconds, before->id,
                           position.originTime < 0 ? before->duration : position.originTime, effect);
    applyLayered2DCommands(*scene_, *next, rows);
    next->meshEnabled = position.mesh;
    next->particlesEnabled = position.particles;
    if (next->transition && (!position.mesh || !position.particles)) {
        auto origin = std::make_shared<Layered2DState>(*next->transition->outgoing);
        origin->meshEnabled = position.mesh;
        origin->particlesEnabled = position.particles;
        next->transition->outgoing = std::move(origin);
    }
    cursor_ = position;
    frame_ = std::move(next);
}

const std::vector<LayeredSequencePreview::Node>& LayeredSequencePreview::nodes() const {
    static const std::vector<Node> empty;
    return story_ ? story_->nodes() : empty;
}

Json LayeredSequencePreview::describe() const {
    auto list = Json::array();
    for (const auto& node : nodes()) {
        Json entry = {{"id", node.id}, {"duration", node.duration}};
        if (!node.chapter.empty()) {
            entry["chapter"] = node.chapter;
            entry["fragment"] = node.fragment;
            entry["speaker"] = story_->speaker(story_->node(node.id));
        }
        const auto& authored = story_->node(node.id);
        entry["transitionEffect"] = authored.value("transitionEffect", Json::object());
        entry["tracks"] = authored.value("tracks", Json::array());
        entry["audio"] = authored.value("audio", Json::array());
        list.push_back(std::move(entry));
    }
    Json current = Json::object();
    if (story_ && !cursor_.id.empty() && story_->contains(cursor_.id)) {
        current["id"] = cursor_.id;
        current["audio"] = story::activeCues(story_->node(cursor_.id), cursor_.seconds);
        current["transitionEffect"] = story_->node(cursor_.id).value("transitionEffect", Json::object());
        current["preview"] = {{"origin", cursor_.origin}, {"originTime", cursor_.originTime},
                              {"mode", cursor_.mode}, {"rule", cursor_.rule},
                              {"mesh", cursor_.mesh}, {"particles", cursor_.particles}};
    }
    return {{"nodes", std::move(list)}, {"node", cursor_.id}, {"seconds", cursor_.seconds},
            {"current", std::move(current)}, {"error", error_}};
}
} // namespace azurerender
