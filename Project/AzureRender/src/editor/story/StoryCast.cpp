#include "editor/story/StoryCast.hpp"
#include "assets/Layered2DState.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace azurerender::story {
namespace {
using Json = nlohmann::json;

const Json& actorById(const Json& document, const std::string& id) {
    if (!document.contains("cast") || !document.at("cast").contains(id))
        throw std::invalid_argument("Unknown cast actor: " + id);
    return document.at("cast").at(id);
}

std::set<std::string> occupiedLayers(const Json& document) {
    std::set<std::string> used;
    for (const auto& actor : document.at("cast"))
        for (const auto& id : actor.at("layers")) used.insert(id.get<std::string>());
    for (const auto& preset : document.at("presets"))
        for (const auto& row : preset)
            if (row.at(0) == "pose") used.insert(row.at(1).get<std::string>());
    if (document.contains("hotspots"))
        for (const auto& region : document.at("hotspots")) used.insert(region.value("layer",""));
    return used;
}

// A replacement keeps all existing animation. A removal is allowed only
// when it cannot leave a direct sprite track or an actor key orphaned.
void retarget(Json& node, const Json& before, const Json* after,
              const std::string& from, const std::string& to) {
    const auto& layers = before.at("layers");
    const auto requireTarget = [&] {
        if (!after) throw std::invalid_argument("Move or remove this actor's animation keys first.");
    };
    const auto remap = [&](Json& ref) {
        const auto it = std::find(layers.begin(), layers.end(), ref);
        if (it == layers.end()) return;
        requireTarget();
        if (layers.size() != after->at("layers").size())
            throw std::invalid_argument("Direct sprite keys require matching layer counts.");
        ref = after->at("layers").at(static_cast<std::size_t>(it - layers.begin()));
    };
    if (node.contains("timeline")) {
        auto& timeline = node.at("timeline");
        for (const auto* lane : {"pose", "expression"}) {
            if (!timeline.contains(lane)) continue;
            for (auto& key : timeline.at(lane)) {
                if (key.at("actor") != from) continue;
                requireTarget();
                key.at("actor") = to;
            }
        }
    }
    for (const auto* cycle : {"blink", "mouth"})
        if (node.contains(cycle)) remap(node.at(cycle).at("item"));
    if (node.contains("tracks"))
        for (auto& track : node.at("tracks"))
            for (const auto* end : {"from", "to"}) {
                auto& row = track.at(end);
                if (row.at(0) == "pose") remap(row.at(1));
            }
    // A removed speaker may still speak off screen.
    if (after && node.value("speakerActor","") == from) node["speakerActor"] = to;
}
} // namespace

Json castPlan(const Json& document, const Layered2DScene& scene, const std::string& source) {
    const auto& actor = actorById(document, source);
    const auto used = occupiedLayers(document);
    Json requirements = Json::array(), available = Json::array();
    std::vector<std::size_t> needs, slots;
    for (const auto& layer : actor.at("layers")) {
        const auto id = layer.get<std::string>();
        std::size_t highest = 0;
        for (const auto& expression : actor.at("expressions"))
            highest = std::max(highest, expression.value(id, std::size_t{0}));
        requirements.push_back({{"id", id}, {"variants", highest}});
        needs.push_back(highest);
    }
    for (const auto& item : scene.items) {
        if (item.image.empty() || item.id.empty() || item.id.size() > 64 || used.count(item.id)) continue;
        available.push_back({{"id", item.id}, {"image", item.image}, {"variants", item.variants.size()}});
        slots.push_back(item.variants.size());
    }
    // Capacities are nested. Reserve the largest slot for the largest need.
    std::sort(needs.rbegin(), needs.rend());
    std::sort(slots.rbegin(), slots.rend());
    bool fits = slots.size() >= needs.size() && document.at("cast").size() < 128;
    for (std::size_t i = 0; fits && i < needs.size(); ++i) fits = slots[i] >= needs[i];
    return {{"requirements", std::move(requirements)}, {"available", std::move(available)}, {"canCopy", fits}};
}

Json copyCast(const Json& document, const Layered2DScene& scene, const Json& request) {
    const auto source = request.at("source").get<std::string>();
    auto actor = actorById(document, source);
    if (request.at("expected") != actor) throw std::invalid_argument("Source actor changed. Refresh the cast.");
    const auto plan = castPlan(document, scene, source);
    const auto& mapping = request.at("mapping");
    if (!plan.at("canCopy").get<bool>() || mapping.size() != actor.at("layers").size())
        throw std::invalid_argument("Map each source layer to a separate, available sprite.");
    std::map<std::string,std::size_t> available;
    for (const auto& slot : plan.at("available"))
        available.emplace(slot.at("id").get<std::string>(), slot.at("variants").get<std::size_t>());
    for (const auto& layer : plan.at("requirements")) {
        const auto from = layer.at("id").get<std::string>();
        if (!mapping.contains(from)) throw std::invalid_argument("Missing layer: " + from);
        const auto target = mapping.at(from).get<std::string>();
        const auto it = available.find(target);
        if (it == available.end() || it->second < layer.at("variants").get<std::size_t>())
            throw std::invalid_argument("Unavailable sprite or insufficient variants: " + target);
        available.erase(it);
    }
    actor["name"] = request.at("name");
    for (auto& layer : actor.at("layers")) layer = mapping.at(layer.get<std::string>());
    for (auto& expression : actor.at("expressions")) {
        auto remapped = Json::object();
        for (const auto& [layer, index] : expression.items())
            remapped[mapping.at(layer).get<std::string>()] = index;
        expression = std::move(remapped);
    }
    return actor;
}

void editCastPlacement(const Json& document, Json& node, const Json& request) {
    const auto id = request.at("id").get<std::string>();
    const auto& target = actorById(document, id);
    const auto action = request.at("action").get<std::string>();
    if (!node.contains("actors")) node["actors"] = Json::array();
    auto& actors = node.at("actors");
    if (actors != request.at("expected"))
        throw std::invalid_argument("Cast placements changed. Refresh this line.");
    const auto find = [&](const std::string& key) {
        return std::find_if(actors.begin(), actors.end(), [&](const auto& row) { return row.at("actor") == key; });
    };
    if (action != "remove" && find(id) != actors.end())
        throw std::invalid_argument("Actor is already on stage: " + id);
    if (action == "add") {
        const auto expression = request.at("expression").get<std::string>();
        if (!target.at("expressions").contains(expression)) throw std::invalid_argument("Unknown expression");
        actors.push_back({{"actor", id}, {"expression", expression},
                          {"offset", request.value("offset", Json::array({0,0}))}});
    } else if (action == "replace" || action == "remove") {
        const bool replace = action == "replace";
        const auto from = replace ? request.at("from").get<std::string>() : id;
        const auto it = find(from);
        if (it == actors.end()) throw std::invalid_argument("Actor is not on stage: " + from);
        retarget(node, actorById(document, from), replace ? &target : nullptr, from, id);
        if (replace) it->at("actor") = id;
        else actors.erase(it);
    } else throw std::invalid_argument("Unknown cast action");
}
} // namespace azurerender::story
