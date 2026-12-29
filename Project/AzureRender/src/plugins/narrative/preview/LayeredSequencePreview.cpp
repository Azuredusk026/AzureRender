#include "plugins/narrative/preview/LayeredSequencePreview.hpp"

#include "plugins/narrative/authoring/StoryTimeline.hpp"
#include "runtime/Layered2DCommands.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace azurerender {
namespace {
using Json = nlohmann::json;
} // namespace

void LayeredSequencePreview::load(std::shared_ptr<const Layered2DScene> scene, Json value,
                                  story::StoryDocument::Catalog catalog) {
    if (!scene) throw std::invalid_argument("Expected a layered sequence");
    auto document = std::make_shared<const story::StoryDocument>(std::move(value), *scene, std::move(catalog));
    *this = {};
    scene_ = std::move(scene);
    story_ = std::move(document);
}

void LayeredSequencePreview::reload(Json value) {
    if (!scene_) throw std::invalid_argument("No layered sequence is bound");
    // Validate the replacement and resample the active branch off to the side.
    // A rejected drag must leave the last good frame and its cursor intact.
    LayeredSequencePreview next;
    next.load(scene_, std::move(value), story_->catalog());
    next.resample(cursor_);
    *this = std::move(next);
}

void LayeredSequencePreview::resample(const Cursor& saved) {
    if (!story_ || saved.id.empty() || !story_->contains(saved.id)) return;
    auto next = saved;
    if (!next.origin.empty() && !story_->contains(next.origin)) {
        next.origin.clear();
        next.originTime = -1;
    }
    seek(next);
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
