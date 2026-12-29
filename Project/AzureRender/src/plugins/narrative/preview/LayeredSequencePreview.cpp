#include "LayeredSequencePreview.hpp"
#include "runtime/Layered2DCommands.hpp"

#include <algorithm>
#include <stdexcept>

namespace azurerender::narrative {
std::shared_ptr<const Layered2DState> sampleLayeredPreview(
    const story::StoryDocument& document, const Layered2DScene& layers,
    const StorySequencePreview::Cursor& position) {
    using Json = nlohmann::json;
    const auto& line = document.node(position.id);
    auto effect = line.value("transitionEffect", Json::object());
    if (!position.mode.empty()) {
        if (position.mode != "off") Layered2DTransition::parse(position.mode);
        effect["kind"] = position.mode;
        if (!effect.contains("duration") && line.value("transition", 0.) == 0) effect["duration"] = 1.;
    }
    if (!position.rule.empty()) effect["rule"] = position.rule;
    if (effect.value("kind", "") == "wipe" && effect.value("rule", "").empty()) {
        if (layers.rules.empty()) throw std::invalid_argument("Declare a rule texture before previewing a wipe");
        effect["rule"] = layers.rules.front();
    }
    if (effect.contains("rule") && effect.at("rule") != "" &&
        std::find(layers.rules.begin(), layers.rules.end(), effect.at("rule").get<std::string>()) == layers.rules.end())
        throw std::invalid_argument("Unknown preview rule");
    const auto target = std::find_if(document.nodes().begin(), document.nodes().end(),
        [&](const auto& n) { return n.id == position.id; });
    auto before = document.nodes().end();
    if (!position.origin.empty()) {
        before = std::find_if(document.nodes().begin(), document.nodes().end(), [&](const auto& n) { return n.id == position.origin; });
        if (before == document.nodes().end()) throw std::invalid_argument("Unknown incoming branch");
    } else if (!effect.empty() && target != document.nodes().begin() && target != document.nodes().end()) {
        before = std::prev(target);
    }
    // Always resample both nodes. The order in which the user scrubs is immaterial.
    auto next = std::make_shared<Layered2DState>();
    const auto rows = before == document.nodes().end() ? document.sample(position.id, position.seconds) :
        document.sampleFrom(position.id, position.seconds, before->id,
                           position.originTime < 0 ? before->duration : position.originTime, effect);
    applyLayered2DCommands(layers, *next, rows);
    next->meshEnabled = position.mesh;
    next->particlesEnabled = position.particles;
    if (next->transition && (!position.mesh || !position.particles)) {
        auto origin = std::make_shared<Layered2DState>(*next->transition->outgoing);
        origin->meshEnabled = position.mesh;
        origin->particlesEnabled = position.particles;
        next->transition->outgoing = std::move(origin);
    }
    return next;
}
} // namespace azurerender::narrative
