#include "runtime/LightingVariants.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/LightingScenario.hpp"
#include "runtime/RuntimeLifecycle.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace azurerender {
namespace {
using Selector = ecs::LightingSelector;
using Json = nlohmann::json;

// A runtime script can delete a node. Check the cached index before
// writing and resolve by identity if a preceding node was removed.
template<class T>
T* lookup(std::vector<T>& rows, std::size_t index, const std::string& id) {
    if (index < rows.size() && rows[index].id == id) return &rows[index];
    const auto found = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.id == id; });
    return found == rows.end() ? nullptr : &*found;
}
} // namespace

std::shared_ptr<LightingVariants> LightingVariants::compile(Json& document) {
    if (!document.contains("lightingVariants")) return {};
    const auto& table = document.at("lightingVariants");
    if (document.contains("lightingScenario") || !table.is_object() ||
        !table.at("schemaVersion").is_number_integer() || table.at("schemaVersion") != 1)
        throw std::invalid_argument("Expected a single version 1 lightingVariants table");
    const auto& rows = table.at("entries");
    if (!rows.is_array() || rows.size() < 2 || rows.size() > Selector::kMaxEntries)
        throw std::invalid_argument("Lighting variants require 2 to 32 entries");
    auto result = std::make_shared<LightingVariants>();
    result->selector = table.at("selector").get<std::string>();
    auto& nodes = document.at("nodes");
    result->skyNode = nodes.size();
    const auto controller = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.at("id") == result->selector; });
    if (controller == nodes.end()) throw std::invalid_argument("Missing lighting selector node");
    const auto& initial = controller->at("components").at(Selector::kTypeId).at("data").at("index");
    if (!initial.is_number_integer() || initial < 0 || initial >= rows.size())
        throw std::invalid_argument("Lighting selector outside its table");
    result->initial = initial.get<std::size_t>();

    std::map<std::string, std::uint32_t> masks;
    std::set<std::string> presets, controlled;
    bool replaceSun = false;
    const bool hasFill = rows.front().at("lightingScenario").contains("characterFill");
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& scenario = rows[i].at("lightingScenario");
        const auto preset = scenario.at("preset").get<std::string>();
        if (preset.empty() || !presets.insert(preset).second || !scenario.contains("mainLight") ||
            hasFill != scenario.contains("characterFill") ||
            !scenario.contains("sky") || scenario.at("sky").contains("replaceNodes"))
            throw std::invalid_argument("Lighting variants require distinct presets, main lights and resident skies");
        replaceSun |= scenario.at("mainLight").value("replaceDirectional", false);
        if (scenario.contains("interiorLights"))
            for (const auto& lamp : scenario.at("interiorLights")) controlled.insert(lamp.at("id").get<std::string>());
        const auto& active = rows[i].at("activeNodes");
        if (!active.is_array()) throw std::invalid_argument("Lighting variant requires an activeNodes array");
        for (const auto& key : active) {
            auto& mask = masks[key.get<std::string>()];
            const auto bit = std::uint32_t{1} << i;
            if (mask & bit) throw std::invalid_argument("Duplicate lighting variant member");
            mask |= bit;
        }
    }
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto& node = nodes[i];
        const auto found = masks.find(node.at("id").get_ref<const std::string&>());
        if (found == masks.end()) continue;
        if (node.value("resourceId", "").empty() || !node.at("components").contains("azure.renderable"))
            throw std::invalid_argument("Lighting variant member must be renderable");
        result->members.push_back({found->first, i, found->second});
        node["components"]["azure.renderable"]["data"]["visible"] =
            (found->second & (std::uint32_t{1} << result->initial)) != 0;
        masks.erase(found);
    }
    if (!masks.empty()) throw std::invalid_argument("Unknown lighting variant renderer: " + masks.begin()->first);

    // Compile the small light lists separately. Mesh and animation data are
    // decoded exactly once, irrespective of the number of lighting options.
    for (const auto& row : rows) {
        const auto& scenario = row.at("lightingScenario");
        Json data = {{"nodes", Json::array()}, {"lightingScenario", scenario},
                     {"lights", document.value("lights", Json::array())},
                     {"renderSettings", document.value("renderSettings", Json::object())}};
        lighting::expandScenario(data);
        auto& entry = result->entries.emplace_back();
        entry.name = scenario.at("preset").get<std::string>();
        entry.settings.sceneType = sceneTypeFromString(document.value("sceneType", "character"));
        decodeLevelRenderSettings(entry.settings, data.at("renderSettings"));
        entry.sky = runtimeComponentRegistry().projectRenderComponents(data.at("nodes").back().at("components"));
        const auto& lights = data.at("lights");
        for (std::size_t i = 0; i < lights.size(); ++i) {
            const auto& light = lights[i];
            const auto id = light.at("id").get<std::string>();
            const auto shape = light.value("shape", LightShape{});
            if (id != lighting::kRoot && id != lighting::kFill && !controlled.count(id) &&
                !(replaceSun && shape.type == LightKind::Directional))
                continue;
            entry.lights.push_back({id, i, light.value("color", std::array<float, 3>{1,1,1}),
                light.value("intensity", 1.F), light.value("enabled", true), shape.direction,
                light.value("radius", 5.F), shape.falloff, shape.falloffExponent, shape.specularScale});
        }
    }
    document["lightingScenario"] = rows[result->initial].at("lightingScenario");
    return result;
}

const LightingVariants::Entry& LightingVariants::apply(SceneDocument& frame, RuntimeLifecycle& runtime) const {
    const auto entity = runtime.entity(selector);
    const auto* control = entity == ecs::kInvalidEntity ? nullptr : runtime.world().tryGet<Selector>(entity);
    const auto index = control && control->index >= 0 && std::size_t(control->index) < entries.size()
        ? std::size_t(control->index) : initial;
    const auto& entry = entries.at(index);
    for (const auto& member : members)
        if (auto* node = lookup(frame.nodes, member.index, member.id))
            node->visible = (member.mask & (std::uint32_t{1} << index)) != 0;
    if (auto* sky = lookup(frame.nodes, skyNode, lighting::kRoot)) sky->renderComponents = entry.sky;
    for (const auto& source : entry.lights) {
        auto* target = lookup(frame.lights, source.index, source.id);
        if (!target) continue;
        target->enabled = source.enabled;
        target->color = source.color;
        target->intensity = source.intensity;
        target->shape.direction = source.direction;
        target->radius = source.radius;
        target->shape.falloff = source.falloff;
        target->shape.falloffExponent = source.falloffExponent;
        target->shape.specularScale = source.specularScale;
    }
    return entry;
}
} // namespace azurerender
