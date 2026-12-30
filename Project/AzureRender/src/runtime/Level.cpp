#include "runtime/Level.hpp"
#include "runtime/LevelRenderSettings.hpp"
#include "runtime/LightingScenario.hpp"
#include "runtime/LightingVariants.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/RenderResourceReferences.hpp"
#include "scene/ResidentEnvironment.hpp"
#include "runtime/ColorGradingLutBinding.hpp"
#include "runtime/SkyMaterialBinding.hpp"
#include "runtime/StudioLightLibrary.hpp"
#include "runtime/Prefab.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/MaterialDocument.hpp"
#include "runtime/ObjectShadowComponentCodec.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <atomic>
#include <optional>
#include <set>
#include <string_view>
namespace azurerender {
namespace {
struct LightingScenarioDefaults {
    std::array<float, 3> skyColor;
    float skyIntensity;
    float exposureEv;
};

std::optional<LightingScenarioDefaults> lightingScenarioDefaults(const std::string& name) {
    if (name == "day") return LightingScenarioDefaults{{0.28F, 0.55F, 1.0F}, 1.55F, 0.65F};
    if (name == "sunset") return LightingScenarioDefaults{{1.0F, 0.22F, 0.055F}, 1.25F, 0.25F};
    if (name == "night") return LightingScenarioDefaults{{0.018F, 0.055F, 0.20F}, 0.55F, 0.10F};
    if (name == "cloudy") return LightingScenarioDefaults{{0.46F, 0.62F, 0.68F}, 1.15F, 0.45F};
    return std::nullopt;
}

std::optional<std::string> lightingScenarioName(const nlohmann::json& document,
                                                 const std::filesystem::path& sourcePath) {
    if (!document.contains("lightmapScenarios") || !document.at("lightmapScenarios").is_array()) return std::nullopt;
    const auto sourceName = sourcePath.filename().generic_u8string();
    for (const auto& scenario : document.at("lightmapScenarios")) {
        if (!scenario.is_object() || !scenario.contains("variants") || !scenario.at("variants").is_array()) continue;
        for (const auto& variant : scenario.at("variants")) {
            if (!variant.is_object()) continue;
            const auto levelReference = variant.value("level", std::string{});
            if (levelReference.empty() ||
                std::filesystem::u8path(levelReference).filename().generic_u8string() != sourceName) continue;
            return variant.value("name", std::string{});
        }
    }
    return std::nullopt;
}
} // namespace

Level Level::load(const std::filesystem::path& path, const AssetDatabase& assets) {
    std::ifstream input(path); if (!input) throw std::runtime_error("Cannot open level: " + path.u8string());
    nlohmann::json document; input >> document;
    const auto scenario = lightingScenarioName(document, path);
    if (scenario && document.contains("lightingScenario") && !document.at("lightingScenario").contains("preset"))
        document.at("lightingScenario")["preset"] = *scenario;
    auto level = parse(document, assets);
    // Legacy bakes only supply a name. Explicit lighting is authoritative.
    if (scenario && !document.contains("lightingScenario") && !document.contains("lightingVariants")) {
        if (const auto defaults = lightingScenarioDefaults(*scenario)) {
            auto& settings = level.scene.renderSettings;
            settings.sky.mode = SkyMode::Procedural;
            settings.sky.color = defaults->skyColor;
            settings.sky.intensity = defaults->skyIntensity;
            settings.grade.exposureEv = defaults->exposureEv;
        }
        level.resourceKey += "lightingScenario:" + *scenario;
        level.reloadKey_ += "lightingScenario:" + *scenario;
    }
    return level;
}
Level Level::parse(const nlohmann::json& document, const AssetDatabase& assets,const std::map<std::string,nlohmann::json>& prefabSources) {
    auto expanded = expandPrefabs(document, assets,prefabSources);
    auto variants = LightingVariants::compile(expanded);
    lighting::expandScenario(expanded);
    Level level; level.document_ = document;
    if (expanded.contains("lightingScenario"))
        level.resourceKey = "lightingScenario:" + expanded.at("lightingScenario").dump() + "|";
    level.reloadKey_ = expanded.dump();
    level.scene.sceneId = expanded.at("id").get<std::string>();
    if (level.scene.sceneId.empty()) throw std::runtime_error("Level id must be nonempty");
    const auto sceneType = expanded.value("sceneType", "character");
    level.scene.renderSettings.sceneType=sceneTypeFromString(sceneType);
    if(expanded.contains("renderSettings"))decodeLevelRenderSettings(level.scene.renderSettings,expanded.at("renderSettings"));
    auto& lut=level.scene.renderSettings.grade.lut;
    if(!lut.asset.empty()){
        resolveColorGradingLutSettings(lut,&assets);
        level.resourceKey+="gradeLut:"+lut.resourceFingerprint;level.reloadKey_+="gradeLut:"+lut.resourceFingerprint;
    }
    auto& sky = level.scene.renderSettings.sky;
    resolveStudioLight(sky.world);
    if (sky.world.radiance) {
        const auto key = "world:" + sky.world.radiance->fingerprint + "|";
        level.resourceKey += key;
        level.reloadKey_ += key;
    }
    if (sky.material) {
        resolveSkyImages(sky, assets);
        level.resourceKey += sky.material->images->fingerprint;
        level.reloadKey_ += sky.material->images->fingerprint;
    }
    if (variants) {
        for (auto& entry : variants->entries) {
            entry.settings.grade.lut = lut;
            entry.settings.sky.world = sky.world;
            if (sky.material) setSkyImages(entry.settings.sky, sky.material->images);
        }
        const auto* basis = variants->entries.front().sky->get<scene::ResidentEnvironment>();
        if (!basis) throw std::logic_error("Missing resident environment projection");
        const auto key = "residentEnvironment:" + nlohmann::json(basis->color).dump() + "|";
        level.resourceKey += key;
        level.reloadKey_ += key;
        level.lightingVariants = std::move(variants);
    }
    if(expanded.contains("reflectionProbe")){
        level.scene.reflectionProbe=expanded.at("reflectionProbe").get<ReflectionProbe>();
        if(!level.scene.reflectionProbe.texture.empty()){
            level.scene.reflectionProbe.texture=assets.resolveReference(level.scene.reflectionProbe.texture).u8string();
            level.resourceKey+="reflection:"+level.scene.reflectionProbe.texture;
            for(const auto& record:assets.records())if(record.second.path==std::filesystem::u8path(level.scene.reflectionProbe.texture))
                level.resourceKey+=":"+std::to_string(record.second.fingerprint);
        }
    }
    if(expanded.contains("irradianceVolume")){
        level.scene.irradianceVolume=expanded.at("irradianceVolume").get<IrradianceVolumeBinding>();
        auto resolveGrid=[&](std::string& reference){
            reference=assets.resolveReference(reference).u8string();
            auto key="irradiance:"+reference;
            for(const auto& record:assets.records())if(record.second.path==std::filesystem::u8path(reference))
                key+=":"+std::to_string(record.second.fingerprint);
            level.resourceKey+=key;
            level.reloadKey_+=key;
        };
        auto& binding=level.scene.irradianceVolume;
        if(!binding.asset.empty())resolveGrid(binding.asset);
        for(auto& variant:binding.variants)resolveGrid(variant.asset);
        if(!binding.variants.empty())level.resourceKey+="irradianceVariants:"+nlohmann::json(binding).dump();
    }
    if(expanded.contains("viewFog")){
        level.scene.viewFog=expanded.at("viewFog").get<ViewFogBinding>();
        auto& reference=level.scene.viewFog.asset;
        if(!reference.empty()){
            reference=assets.resolveReference(reference).u8string();
            std::string key="viewFog:"+reference;
            for(const auto& record:assets.records())if(record.second.path==std::filesystem::u8path(reference))
                key+=":"+std::to_string(record.second.fingerprint);
            level.resourceKey+=key;
            level.reloadKey_+=key;
        }
        level.resourceKey+="viewFogBinding:"+nlohmann::json(level.scene.viewFog).dump();
    }
    std::set<std::string> resources;
    for (const auto& source : expanded.at("resources")) {
        SceneResource resource{source.at("id").get<std::string>(), "gltf", assets.resolveReference(source.at("asset").get<std::string>())};
        if (resource.id.empty() || !resources.insert(resource.id).second) throw std::runtime_error("Duplicate level resource");
        level.scene.resources.push_back(std::move(resource));
        for (const auto& record : assets.records())
            if (record.second.path == level.scene.resources.back().path)
                level.reloadKey_ += ":" + std::to_string(record.second.fingerprint);
    }
    const auto registry = reflection::makeRuntimeRegistry();
    for (const auto& source : expanded.at("nodes")) {
        SceneNode node; node.id = source.at("id").get<std::string>(); node.name = source.value("name", node.id);
        node.parentId = source.value("parentId", ""); node.resourceId = source.value("resourceId", "");
        node.prefabSource = source.value("prefabSource", ""); node.instanceOf = source.value("instanceOf", "");
        node.materialSlots=source.value("materialSlots",std::map<std::string,std::string>{});
        if (!node.resourceId.empty() && !resources.count(node.resourceId)) throw std::runtime_error("Node references unknown resource");
        node.visible = !node.resourceId.empty();
        auto data = source.value("components", nlohmann::json::object()); validateComponents(data);
        node.objectShadow=objectShadowFromComponents(data);
        if (const auto& table = level.lightingVariants; table && level.scene.nodes.size() == table->skyNode) {
            node.renderComponents = table->skyViews.empty()
                ? table->entries.at(table->initial).sky
                : table->skyViews.at(table->initialSky).skies.at(table->initial);
        } else {
            node.renderComponents = runtimeComponentRegistry().projectRenderComponents(data);
        }
        const auto mesh = scene::componentMeshReference(node.renderComponents.get());
        if (!mesh.empty()) {
            level.resourceKey += "componentMesh:" + std::to_string(mesh.size()) + ":";
            level.resourceKey.append(mesh);
        }
        if (data.contains("azure.transform")) {
            ecs::TransformComponent transform; registry.decode("azure.transform", &transform, data.at("azure.transform"));
            node.translation = transform.translation; node.rotation = transform.rotation; node.scale = transform.scale;
        }
        if (data.contains("azure.renderable")) {
            ecs::RenderableComponent renderable; registry.decode("azure.renderable", &renderable, data.at("azure.renderable"));
            node.visible = renderable.visible && !node.resourceId.empty();
        }
        if (!level.components.emplace(node.id, std::move(data)).second) throw std::runtime_error("Duplicate level node");
        level.scene.nodes.push_back(std::move(node));
    }
    for(const auto& variant:level.scene.irradianceVolume.variants){
        auto node=std::find_if(level.scene.nodes.begin(),level.scene.nodes.end(),
            [&](const auto& candidate){return candidate.id==variant.activationNode;});
        if(node==level.scene.nodes.end()||node->resourceId.empty())
            throw std::invalid_argument("Irradiance activation requires a renderable level node");
    }
    if(!level.scene.viewFog.activationNode.empty()&&!level.components.count(level.scene.viewFog.activationNode))
        throw std::invalid_argument("View fog activation node is missing from the level");
    std::set<std::string> lights;
    for (const auto& source : expanded.value("lights", nlohmann::json::array())) {
        SceneLight light; light.id = source.at("id").get<std::string>(); light.nodeId = source.at("nodeId").get<std::string>();
        light.color = source.value("color", light.color); light.intensity = source.value("intensity", light.intensity);
        light.radius = source.value("radius", light.radius); light.enabled = source.value("enabled", light.enabled);
        light.shape = source.value("shape", LightShape{});
        if (!lights.insert(light.id).second || !level.components.count(light.nodeId) || !std::isfinite(light.intensity) || light.intensity < 0
            || !std::isfinite(light.radius) || light.radius <= 0) throw std::runtime_error("Invalid level light");
        level.scene.lights.push_back(std::move(light));
    }
    for(const auto& resource:level.scene.resources){
        level.resourceKey+=resource.path.generic_u8string()+":";
        for(const auto& record:assets.records())if(record.second.path==resource.path)level.resourceKey+=std::to_string(record.second.fingerprint);
    }
    resolveSceneMaterials(level.scene,assets);
    for(const auto& node:level.scene.nodes)for(const auto& [slot,binding]:node.resolvedMaterials){level.resourceKey+=slot+":"+binding.path+":"+binding.fingerprint;level.reloadKey_+=slot+":"+binding.fingerprint;}
    scene::validateRenderReferences(level.scene);
    RuntimeLifecycle validation; validation.loadScene(level.scene);
    return level;
}
void Level::save(const std::filesystem::path& path) const {
    static std::atomic<std::uint64_t> sequence{0};
    const auto temporary = std::filesystem::u8path(path.u8string() + ".tmp."
        + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())
        + "." + std::to_string(sequence++));
    try {
        { std::ofstream output(temporary, std::ios::binary);
          output << document_.dump(2) << '\n'; output.flush();
          if (!output) throw std::runtime_error("Cannot save complete level"); }
        std::filesystem::rename(temporary, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}
void Level::setComponent(const std::string& node, const std::string& type, const nlohmann::json& envelope, const AssetDatabase& assets) {
    auto document = document_;
    if (!components.count(node)) throw std::runtime_error("Unknown level node: " + node);
    bool found = false;
    for (auto& source : document["nodes"]) if (source.at("id") == node) { source["components"][type] = envelope; found = true; }
    if (!found) for (auto& instance : document["prefabs"]) {
        const auto prefix = instance.at("instance").get<std::string>() + ":";
        if (node.rfind(prefix, 0) == 0) { instance["overrides"][node.substr(prefix.size())]["components"][type] = envelope; found = true; break; }
    }
    if (!found) throw std::runtime_error("Cannot locate serialized node");
    *this = parse(document, assets);
}
} // namespace azurerender
