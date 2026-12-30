#pragma once

#include "scenes/mesh/MeshProgramTypes.hpp"
#include "render/DeformedBounds.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include "render/scene_passes/SceneEmission.hpp"
#include "foundation/ImmutableBytes.hpp"
#include <unordered_map>

namespace azurerender::mesh {

struct MeshInventory {
    bool faceSdfPrepared = false, platformPrepared = false;
    // Mesh keys index the same sequence in ResourceLayout, SceneMeshStore and
    // SceneMaterialTable. Slot zero also supplies the preview and playback UI.
    // The vector is sized once before preparation. Recording borrows stable slots.
    std::vector<LoadedAsset> meshes{1};
    [[nodiscard]] std::uint32_t meshResourceCount() const noexcept {
        return static_cast<std::uint32_t>(meshes.size());
    }
    std::vector<JointBounds> jointBounds;
    std::optional<std::uint32_t> faceSdfHeadNode;
    std::unordered_map<std::string, std::size_t> loadedResourceMeshKeys;
    // Normalized bind-pose head basis. Imported joint axes are not guaranteed
    // to match the model's semantic left/up/forward axes, so runtime lighting
    // uses the current head rotation relative to this reference basis.
    std::array<float, 9> faceSdfBindBasis{
        1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F,
    };
    SceneMaterialTable materials;
    SceneEmissionTracks emissionTracks;
    std::unique_ptr<ImmutableBytePool> pixels;
    std::optional<SceneMeshStore> gpu;
    // Loaded bind poses are shared immutable inputs. Animated or edited poses
    // own separate values, while every instance retains its model and GPU slice.
    std::vector<std::shared_ptr<const AssetPose>> loadedBindPoses;
    std::vector<PreparedAssetAnimations> loadedAnimations;
};

} // namespace azurerender::mesh
