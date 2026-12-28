#include "runtime/LightingVariants.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/LightingScenario.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/ResidentEnvironment.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace azurerender {
namespace {
using Selector = ecs::LightingSelector;
using Json = nlohmann::json;
using Masks = std::map<std::string, std::uint32_t>;

std::size_t readInitial(const Json& nodes, const std::string& selector, const Json& rows) {
    if (!rows.is_array() || rows.size() < 2 || rows.size() > Selector::kMaxEntries)
        throw std::invalid_argument("Lighting or sky variants require 2 to 32 entries");
    const auto controller = std::find_if(nodes.begin(), nodes.end(),
        [&](const auto& node) { return node.at("id") == selector; });
    if (controller == nodes.end()) throw std::invalid_argument("Missing lighting selector node");
    const auto& initial = controller->at("components").at(Selector::kTypeId).at("data").at("index");
    if (!initial.is_number_integer() || initial < 0 || initial >= rows.size())
        throw std::invalid_argument("Lighting selector outside its table");
    return initial.get<std::size_t>();
}

std::size_t selection(RuntimeLifecycle& runtime, const std::string& id, std::size_t count, std::size_t fallback) {
    const auto entity = runtime.entity(id);
    const auto* control = entity == ecs::kInvalidEntity ? nullptr : runtime.world().tryGet<Selector>(entity);
    return control && control->index >= 0 && std::size_t(control->index) < count
        ? std::size_t(control->index) : fallback;
}

void recordMembers(Masks& masks, const Json& active, std::size_t index) {
    if (!active.is_array()) throw std::invalid_argument("Variant requires an activeNodes array");
    const auto bit = std::uint32_t{1} << index;
    for (const auto& key : active) {
        auto& mask = masks[key.get<std::string>()];
        if (mask & bit) throw std::invalid_argument("Duplicate variant member");
        mask |= bit;
    }
}

void bindMembers(Json& nodes, Masks& masks, std::size_t initial, std::vector<LightingVariants::Member>& members) {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto& node = nodes[i];
        const auto found = masks.find(node.at("id").get_ref<const std::string&>());
        if (found == masks.end()) continue;
        if (node.value("resourceId", "").empty() || !node.at("components").contains("azure.renderable"))
            throw std::invalid_argument("Variant member must be renderable");
        members.push_back({found->first, i, found->second});
        node["components"]["azure.renderable"]["data"]["visible"] =
            (found->second & (std::uint32_t{1} << initial)) != 0;
        masks.erase(found);
    }
    if (!masks.empty()) throw std::invalid_argument("Unknown variant renderer: " + masks.begin()->first);
}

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
    auto result = std::make_shared<LightingVariants>();
    result->selector = table.at("selector").get<std::string>();
    auto& nodes = document.at("nodes");
    result->skyNode = nodes.size();
    result->initial = readInitial(nodes, result->selector, rows);

    Masks masks;
    std::set<std::string> presets, controlled;
    bool replaceSun = false;
    bool overrideIrradiance = false;
    const bool hasFill = rows.front().at("lightingScenario").contains("characterFill");
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& scenario = rows[i].at("lightingScenario");
        const auto preset = scenario.at("preset").get<std::string>();
        if (preset.empty() || !presets.insert(preset).second || !scenario.contains("mainLight") ||
            hasFill != scenario.contains("characterFill") ||
            !scenario.contains("sky") || scenario.at("sky").contains("replaceNodes"))
            throw std::invalid_argument("Lighting variants require distinct presets, main lights and resident skies");
        replaceSun |= scenario.at("mainLight").value("replaceDirectional", false);
        overrideIrradiance |= scenario.contains("irradianceIntensity");
        if (scenario.contains("interiorLights"))
            for (const auto& lamp : scenario.at("interiorLights")) controlled.insert(lamp.at("id").get<std::string>());
        recordMembers(masks, rows[i].at("activeNodes"), i);
    }
    bindMembers(nodes, masks, result->initial, result->members);
    float baseIntensity = 1.F;
    if (overrideIrradiance) {
        if (!document.contains("irradianceVolume") || !document.at("irradianceVolume").is_object())
            throw std::invalid_argument("Irradiance controls require an irradianceVolume");
        baseIntensity = lighting::number(document.at("irradianceVolume").value("intensity", Json(1.)),
                                         0, std::numeric_limits<float>::max());
    }

    // Capture the level colour before any preset overrides it. This internal
    // projection never becomes a component in the authored JSON or ECS.
    scene::ResidentEnvironment basis;
    if (document.contains("renderSettings") && document.at("renderSettings").contains("skyColor"))
        basis.color = lighting::triple(document.at("renderSettings").at("skyColor"), 0, 1);
    const auto projectSky = [&](const Json& components) {
        const auto projected = runtimeComponentRegistry().projectRenderComponents(components);
        if (!projected || !projected->get<scene::SkyLayer>())
            throw std::invalid_argument("Missing resident sky projection");
        auto snapshot = std::make_shared<scene::RenderComponentSet>(*projected);
        snapshot->values.emplace(scene::ResidentEnvironment::kTypeId, basis);
        return snapshot;
    };

    // Compile the small light lists separately. Mesh and animation data are
    // decoded exactly once, irrespective of the number of lighting options.
    for (const auto& row : rows) {
        const auto& scenario = row.at("lightingScenario");
        Json data = {{"nodes", Json::array()}, {"lightingScenario", scenario},
                     {"lights", document.value("lights", Json::array())},
                     {"renderSettings", document.value("renderSettings", Json::object())}};
        // Resolve sparse overrides from the level, never from the previous
        // frame. The volume, activation nodes and asset keys stay resident.
        if (overrideIrradiance) data["irradianceVolume"] = {{"intensity",baseIntensity}};
        lighting::expandScenario(data);
        auto& entry = result->entries.emplace_back();
        if (overrideIrradiance) entry.irradianceIntensity = data.at("irradianceVolume").at("intensity").get<float>();
        entry.name = scenario.at("preset").get<std::string>();
        entry.settings.sceneType = sceneTypeFromString(document.value("sceneType", "character"));
        decodeLevelRenderSettings(entry.settings, data.at("renderSettings"));
        entry.sky = projectSky(data.at("nodes").back().at("components"));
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
    if (table.contains("skyViews")) {
        const auto& views = table.at("skyViews");
        const auto& options = views.at("entries");
        result->skySelector = views.at("selector").get<std::string>();
        if (result->skySelector == result->selector)
            throw std::invalid_argument("Sky and lighting selectors must be independent");
        result->initialSky = readInitial(nodes, result->skySelector, options);
        std::set<std::string> names;
        for (std::size_t i = 0; i < options.size(); ++i) {
            const auto& option = options[i];
            auto& view = result->skyViews.emplace_back();
            view.name = option.at("name").get<std::string>();
            if (view.name.empty() || view.name.size() > 128 || !names.insert(view.name).second)
                throw std::invalid_argument("Invalid or duplicate sky view name");
            if (option.contains("activeNodes")) recordMembers(masks, option.at("activeNodes"), i);
            const auto& patch = option.at("sky");
            if (!patch.is_object() || patch.contains("enabled"))
                throw std::invalid_argument("Expected a sky view parameter object");
            for (const auto& entry : result->entries) {
                if (patch.empty()) {
                    view.skies.push_back(entry.sky);
                    continue;
                }
                auto envelopes = entry.sky->envelopes;
                envelopes.at(scene::SkyLayer::kTypeId).at("data").update(patch);
                view.skies.push_back(projectSky(envelopes));
            }
            if (i == result->initialSky) document["lightingScenario"]["sky"].update(patch);
        }
        for (const auto& member : result->members)
            if (masks.count(member.id)) throw std::invalid_argument("Sky and lighting both control " + member.id);
        bindMembers(nodes, masks, result->initialSky, result->skyMembers);
    }
    return result;
}

const LightingVariants::Entry& LightingVariants::apply(SceneDocument& frame, RuntimeLifecycle& runtime,
                                                        const SkyView** selectedView) const {
    const auto index = selection(runtime, selector, entries.size(), initial);
    const auto& entry = entries.at(index);
    const auto show = [&](const auto& group, std::size_t selected) {
        for (const auto& member : group)
            if (auto* node = lookup(frame.nodes, member.index, member.id))
                node->visible = (member.mask & (std::uint32_t{1} << selected)) != 0;
    };
    show(members, index);
    const SkyView* view = nullptr;
    if (!skyViews.empty()) {
        const auto choice = selection(runtime, skySelector, skyViews.size(), initialSky);
        view = &skyViews.at(choice);
        show(skyMembers, choice);
    }
    if (selectedView) *selectedView = view;
    if (entry.irradianceIntensity) frame.irradianceVolume.intensity = *entry.irradianceIntensity;
    if (auto* sky = lookup(frame.nodes, skyNode, lighting::kRoot))
        sky->renderComponents = view ? view->skies.at(index) : entry.sky;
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
