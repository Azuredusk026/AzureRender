#pragma once

#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <filesystem>

#include "scene/TransformMath.hpp"
#include "assets/MaterialBinding.hpp"
#include "ecs/LightShape.hpp"
#include "render/ReflectionProbe.hpp"
#include "render/IrradianceVolumeBinding.hpp"
#include "render/ViewFogBinding.hpp"
#include "ecs/ObjectShadow.hpp"
#include <map>
#include <memory>
#include <optional>

namespace azurerender::scene {
struct RenderComponentSet;

// One gltf asset a scene references. The first resource is the hero asset:
// its skinning and animation features stay fully active. Later resources
// render at bind pose in the current stage.
struct SceneResourceDesc {
    std::string id;
    std::string path;
    std::map<std::string,MaterialBinding> materials;
};

// One placed occurrence. Nodes sharing a resourceId instance the same mesh
// with different transforms.
struct SceneNodeDesc {
    std::string id;
    std::string resourceId;
    std::string parentId;
    std::array<float, 3> translation{0.0F, 0.0F, 0.0F};
    std::array<float, 3> rotation{0.0F, 0.0F, 0.0F};
    std::array<float, 3> scale{1.0F, 1.0F, 1.0F};
    bool visible = true;
    std::optional<ecs::ObjectShadowComponent> objectShadow;
    std::shared_ptr<const scene::RenderComponentSet> renderComponents;
};

struct SceneLightDesc {
    std::string id;
    std::string nodeId;
    std::array<float, 3> position{0.0F, 0.0F, 0.0F};
    std::array<float, 3> color{1.0F, 1.0F, 1.0F};
    float intensity = 1.0F;
    float radius = 5.0F;
    bool enabled = true;
    LightShape shape;
};

// Engine-provided scene content for renderers. Replaces the single-asset
// assumption: a scene is a set of assets and placed nodes, and renderers
// build instances from it.
struct SceneDescription {
    std::vector<SceneResourceDesc> resources;
    std::vector<SceneNodeDesc> nodes;
    std::vector<SceneLightDesc> lights;
    ReflectionProbe reflectionProbe;
    IrradianceVolumeBinding irradianceVolume;
    ViewFogBinding viewFog;
    std::uint64_t layoutGeneration = 0;
};

struct ResourceLayout {
    std::vector<std::string> paths;
    std::vector<std::string> keys;
    std::vector<std::map<std::string,MaterialBinding>> materials;
    std::unordered_map<std::string,std::size_t> identities;
    explicit ResourceLayout(const SceneDescription& scene) {
        for(const auto& resource:scene.resources){
            const auto path=std::filesystem::u8path(resource.path).lexically_normal().generic_u8string();
            auto key=path;
            for(const auto& [slot,binding]:resource.materials)key+="|"+std::to_string(slot.size())+":"+slot+":"+binding.path+":"+binding.fingerprint;
            auto found=std::find(keys.begin(),keys.end(),key);
            const auto index=static_cast<std::size_t>(found-keys.begin());
            if(found==keys.end()){paths.push_back(path);keys.push_back(key);materials.push_back(resource.materials);}
            identities.emplace(resource.id,index);
        }
    }
    std::size_t meshKey(const std::string& id) const {
        const auto found=identities.find(id);return found==identities.end()?paths.size():found->second;
    }
};

// Resolves editor node links into deterministic world transforms. The
// serializer owns node ids; the renderer consumes this compact array and does
// not need to know how the document is stored. A missing parent is treated as
// a root. Cycles keep the local transform and are reported by the caller via
// the optional cycle count.
[[nodiscard]] inline std::vector<azurerender::internal::Matrix4>
resolveNodeWorldTransforms(
    const SceneDescription& scene,
    std::size_t* cycleCount = nullptr) {
    std::unordered_map<std::string, std::size_t> indices;
    indices.reserve(scene.nodes.size());
    for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
        if (!scene.nodes[index].id.empty()) {
            indices.emplace(scene.nodes[index].id, index);
        }
    }
    std::vector<azurerender::internal::Matrix4> result(scene.nodes.size());
    std::vector<std::uint8_t> state(scene.nodes.size(), 0);
    if (cycleCount != nullptr) {
        *cycleCount = 0;
    }
    const auto visit = [&](const std::size_t index, auto&& self)
        -> azurerender::internal::Matrix4 {
        if (state[index] == 2) {
            return result[index];
        }
        const SceneNodeDesc& node = scene.nodes[index];
        const azurerender::internal::Matrix4 local = composeTrs(
            node.translation, node.rotation, node.scale);
        if (state[index] == 1) {
            if (cycleCount != nullptr) {
                ++*cycleCount;
            }
            state[index] = 2;
            result[index] = local;
            return local;
        }
        state[index] = 1;
        azurerender::internal::Matrix4 world = local;
        const auto parent = indices.find(node.parentId);
        if (!node.parentId.empty() && parent != indices.end()
            && parent->second != index) {
            world = azurerender::internal::multiply(
                self(parent->second, self), local);
        }
        state[index] = 2;
        result[index] = world;
        return world;
    };
    for (std::size_t index = 0; index < scene.nodes.size(); ++index) {
        static_cast<void>(visit(index, visit));
    }
    return result;
}

}  // namespace azurerender::scene
