#pragma once
#include "runtime/AnimationStateMachine.hpp"
#include "runtime/AudioRuntime.hpp"
#include "runtime/AssetDatabase.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/GameComponents.hpp"
#include "render/RenderContext.hpp"
#include <set>
#include <unordered_map>
class PreparedAssetAnimations;
namespace azurerender {
class PhysicsWorld;
class PosePostProcessStack;
class PresentationRuntime {
public:
    PresentationRuntime(RuntimeLifecycle& runtime,AssetDatabase& assets,bool device=true);
    ~PresentationRuntime();
    void update(double delta);
    void updateCharacterPose(const scene::SceneDescription& scene, const PhysicsWorld& physics, double delta,
                          bool observe = false);
    void setAnimationParameters(ecs::Entity entity, const nlohmann::json& parameters,
                                const std::string& expectedType = {});
    nlohmann::json lookAtObservation(const std::string& node) const;
    nlohmann::json takeAnimationEvents(ecs::Entity entity);
    nlohmann::json footPlantObservation(const std::string& node) const;
    nlohmann::json springBoneObservation(const std::string& node) const;
    void play(ecs::Entity entity);
    void stop(ecs::Entity entity);
    void pause(ecs::Entity entity, bool paused);
    bool playing(ecs::Entity entity) const;
    double audioPosition(ecs::Entity entity) const;
    const std::vector<NodeAnimationFrame>& animations() const { return frames_; }
    const std::vector<std::string>& errors() const { return errors_; }
    std::string uiDocument();
    std::uint64_t audioStarts() const { return starts_; }
    std::size_t soundCount() const { return sounds_.size(); }
    double mixedEnergy() const { return energy_; }
    bool hasAudioDevice() const { return audio_.hasDevice(); }
private:
    void synchronize();
    void synchronizeAudio();
    void mixAudio(double delta);
    void reportFailure(const std::string& key, const std::exception& error);
    AudioRuntime::Handle requireAudioSource(ecs::Entity entity);
    RuntimeLifecycle& runtime_;
    AssetDatabase& assets_;
    AudioRuntime audio_;
    struct Animation {
        std::string asset, state, node;
        AnimationStateMachine machine;
        LocomotionBlendState locomotion;
        std::unique_ptr<PosePostProcessStack> post;
    };
    struct Sound { std::string asset,node;AudioRuntime::Handle handle;float volume;bool loop; };
    struct CachedPresentationMesh {
        std::uint64_t fileSize = 0;
        std::int64_t mtimeTicks = 0;
        std::shared_ptr<const LoadedAsset> mesh;
        std::shared_ptr<const PreparedAssetAnimations> animations;
    };
    const CachedPresentationMesh& loadCachedPresentationMesh(const std::string& path);
    const Sound* activeAudioSource(ecs::Entity entity) const;
    std::map<ecs::Entity,Animation> animations_;
    std::map<ecs::Entity,Sound> sounds_;
    std::unordered_map<std::string, CachedPresentationMesh> meshCache_;
    std::set<std::string> failed_;
    std::vector<NodeAnimationFrame> frames_;
    std::vector<std::string> errors_;
    std::uint64_t revision_=0,starts_=0;
    double energy_=0;
};
}
