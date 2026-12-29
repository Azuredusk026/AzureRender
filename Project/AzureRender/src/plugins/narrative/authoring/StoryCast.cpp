#include "plugins/narrative/authoring/StoryCast.hpp"
#include "assets/Layered2DBindings.hpp"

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
    std::size_t spriteCount = 0, extraBindings = 0;
    const auto& layers = actor.at("layers");
    for (const auto& item : scene.items) {
        if (!item.image.empty() && std::find(layers.begin(), layers.end(), item.id) != layers.end()) {
            ++spriteCount;
            extraBindings += 1 + item.variants.size();
        }
        if (item.image.empty() || item.id.empty() || item.id.size() > 64 || used.count(item.id)) continue;
        available.push_back({{"id", item.id}, {"image", item.image}, {"variants", item.variants.size()}});
        slots.push_back(item.variants.size());
    }
    // Capacities are nested. Reserve the largest slot for the largest need.
    std::sort(needs.rbegin(), needs.rend());
    std::sort(slots.rbegin(), slots.rend());
    bool fits = slots.size() >= needs.size() && document.at("cast").size() < 128;
    for (std::size_t i = 0; fits && i < needs.size(); ++i) fits = slots[i] >= needs[i];
    const auto bindings = layeredBindingCount(scene);
    const auto canInstance = spriteCount == needs.size() && document.at("cast").size() < 128 &&
                             bindings + extraBindings <= layeredBindingLimit &&
                             scene.items.size() + spriteCount <= layeredItemLimit;
    return {{"requirements", std::move(requirements)}, {"available", std::move(available)}, {"canCopy", fits},
            {"canInstance", canInstance}, {"items", scene.items.size()}, {"itemLimit", layeredItemLimit},
            {"bindings", bindings}, {"extraBindings", extraBindings}, {"bindingLimit", layeredBindingLimit}};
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

Json appendCastSprites(Json& document, Json& scene, const Json& request) {
    const auto& source = actorById(document, request.at("source").get<std::string>());
    if (request.at("expected") != source) throw std::invalid_argument("Source actor changed. Refresh the cast.");
    const auto id = request.at("id").get<std::string>();
    if (document.at("cast").contains(id)) throw std::invalid_argument("Cast actor already exists: " + id);
    if (request.contains("tint")) {
        const auto color = request.at("tint").get<std::string>();
        if (color.size()!=7 || color[0]!='#' || color.find_first_not_of("0123456789abcdefABCDEF",1)!=std::string::npos)
            throw std::invalid_argument("Use a #RRGGBB sprite tint.");
    }
    auto& items = scene.at("items");
    std::set<std::string> used;
    for (const auto& item : items) used.insert(item.at("id").get<std::string>());
    if (scene.contains("particles"))
        for (const auto& emitter : scene.at("particles")) used.insert(emitter.at("id").get<std::string>());

    // Copy in scene order to preserve equal-depth compositing. Only duplicate
    // sprites already bound to this project. No file references come from input.
    const auto& layers = source.at("layers");
    auto mapping = Json::object();
    const auto initial = items.size();
    unsigned counter = 0;
    for (std::size_t i=0; i<initial; ++i) {
        const auto key = items.at(i).at("id").get<std::string>();
        if (std::find(layers.begin(),layers.end(),key)==layers.end()) continue;
        auto item = items.at(i);
        if (item.at("kind")!="sprite") throw std::invalid_argument("Only sprite groups can be duplicated.");
        std::string name;
        do {
            const auto suffix = "-" + std::to_string(++counter);
            name = id.substr(0,64-suffix.size()) + suffix;
        } while (!used.insert(name).second);
        mapping[key] = name;
        item["id"] = name;
        if (request.contains("tint")) item["color"] = request.at("tint");
        items.push_back(std::move(item));
    }
    for (auto& preset : document.at("presets")) {
        const auto count = preset.size();
        for (std::size_t i=0; i<count; ++i) {
            const auto& row = preset.at(i);
            if (row.at(0)!="motion" && row.at(0)!="deform") continue;
            const auto key = row.at(1).get<std::string>();
            if (!mapping.contains(key)) continue;
            auto copy = row;
            copy.at(1) = mapping.at(key);
            preset.push_back(std::move(copy));
        }
    }
    return mapping;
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
