#include "MaterialDocument.hpp"
#include "assets/AssetDecodeBatch.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include <algorithm>
#include <stdexcept>
namespace azurerender {
MaterialBinding resolveMaterialBinding(const std::string& id,const AssetDatabase& assets){
    const auto& record=assets.records().at(id);
    if(!assetTypeRegistry().matches(record.path,{"material"}))throw std::invalid_argument("Slot overrides require material asset UUIDs");
    const auto document=MaterialDocument::load(record.path);MaterialBinding binding;
    binding.path=record.path.u8string();binding.fingerprint=std::to_string(record.fingerprint);
    for(const auto& texture:document.textures.items()){
        const auto uuid=texture.value().at("asset").get<std::string>();const auto path=assets.resolve(uuid);
        if(!assetTypeRegistry().matches(path,{"image"}))throw std::invalid_argument("Material texture UUID must reference an image");
        binding.textures[uuid]=path.u8string();binding.fingerprint+=":"+std::to_string(assets.records().at(uuid).fingerprint);
    }return binding;
}
void resolveSceneMaterials(SceneDocument& scene, const AssetDatabase& assets) {
    // A material is immutable within one published asset snapshot. Keep the
    // cache local so a later import cannot reuse an outdated UUID binding.
    std::map<std::string, MaterialBinding> bindings;
    std::map<std::string, std::filesystem::path> paths;
    for (const auto& resource : scene.resources) paths.emplace(resource.id, resource.path);
    std::map<std::filesystem::path, std::size_t> indices;
    std::vector<std::filesystem::path> models;
    bool onlyGltf = true;
    for (const auto& node : scene.nodes) {
        if (node.materialSlots.empty()) continue;
        const auto resource = paths.find(node.resourceId);
        if (resource == paths.end()) throw std::invalid_argument("Material overrides require a mesh");
        const auto& path = resource->second;
        if (!indices.emplace(path, models.size()).second) continue;
        models.push_back(path);
        onlyGltf &= path.extension() == ".gltf" || path.extension() == ".glb";
    }

    std::vector<std::vector<std::string>> slots(models.size());
    const auto workers = onlyGltf && models.size() > 16 && detail::useDecodeWindow()
        ? detail::decodeConcurrency(4) : 1;
    detail::decodeAssetBatch(models.size(), workers, [&](std::size_t index) {
        slots[index] = inspectMaterialSlots(models[index]);
    });

    // Preserve atomic publication without copying transforms, animation graphs
    // or the scene's other immutable channels.
    std::vector<decltype(SceneNode::resolvedMaterials)> resolved(scene.nodes.size());
    for (std::size_t i = 0; i < scene.nodes.size(); ++i) {
        const auto& node = scene.nodes[i];
        if (node.materialSlots.empty()) continue;
        const auto& names = slots.at(indices.at(paths.at(node.resourceId)));
        for (const auto& [slot, id] : node.materialSlots) {
            if (std::find(names.begin(), names.end(), slot) == names.end())
                throw std::invalid_argument("Material slot disappeared during reimport: " + slot);
            auto [binding, fresh] = bindings.try_emplace(id);
            if (fresh) binding->second = resolveMaterialBinding(id, assets);
            resolved[i].emplace(slot, binding->second);
        }
    }
    for (std::size_t i = 0; i < scene.nodes.size(); ++i)
        scene.nodes[i].resolvedMaterials.swap(resolved[i]);
}
}
