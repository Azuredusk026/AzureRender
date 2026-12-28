#pragma once
#include "runtime/AnimationStateMachine.hpp"
#include "runtime/AudioRuntime.hpp"
#include "runtime/AssetDatabase.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "runtime/GameComponents.hpp"
#include "render/RenderContext.hpp"
#include <set>

class PreparedAssetAnimations;
namespace azurerender {
class PhysicsWorld;
class Level;
class LevelSession;
class PosePostProcessStack;
class PresentationRuntime {
public:
    PresentationRuntime(RuntimeLifecycle& runtime,AssetDatabase& assets,bool device=true);
    PresentationRuntime(RuntimeLifecycle& runtime, LevelSession& levels, bool device=true);
    ~PresentationRuntime();
    void update(double delta);
    void updateCharacterPose(const scene::SceneDescription& scene, const PhysicsWorld& physics, double delta,
                          bool observe = false);
    void setAnimationParameters(ecs::Entity entity, const nlohmann::json& parameters,
                                const std::string& expectedType = {});
    void setLinkedAnimationParameters(const std::vector<ecs::Entity>& entities, const nlohmann::json& parameters);
    void playAnimationState(ecs::Entity entity, const std::string& state, const nlohmann::json& parameters);
    nlohmann::json lookAtObservation(const std::string& node) const;
    nlohmann::json takeAnimationEvents(ecs::Entity entity);
    nlohmann::json footPlantObservation(const std::string& node) const;
    nlohmann::json springBoneObservation(const std::string& node) const;
    void play(ecs::Entity entity);
    void stop(ecs::Entity entity);
    void pause(ecs::Entity entity, bool paused);
    bool playing(ecs::Entity entity) const;
    double audioPosition(ecs::Entity entity) const;
    float audioEnvelope(ecs::Entity entity) const;
    const std::vector<NodeAnimationFrame>& animations() const { return frames_; }
    const std::vector<std::string>& errors() const { return errors_; }
    std::string uiDocument();
    std::uint64_t audioStarts() const { return starts_; }
    std::size_t soundCount() const { return sounds_.size(); }
    double mixedEnergy() const { return energy_; }
    // Delivered stereo frames, independent of per-source decode buffers.
    std::uint64_t offlineMixedFrames() const { return mixedFrames_; }
    bool hasAudioDevice() const { return audio_.hasDevice(); }
private:
    void synchronize();
    void synchronizeAudio();
    void mixAudio(double delta);
    void reportFailure(const std::string& key, const std::exception& error);
    AudioRuntime::Handle requireAudioSource(ecs::Entity entity);
    AnimationStateMachine& requireAnimator(ecs::Entity entity);
    RuntimeLifecycle& runtime_;
    AssetDatabase& assets_;
    AudioRuntime audio_;
    struct Animation {
        std::string asset, state, node;
        AnimationStateMachine machine;
        std::unique_ptr<PosePostProcessStack> post;
        std::string meshPath;
        std::shared_ptr<const LoadedAsset> mesh;
    };
    struct Sound {
        std::string asset, node;
        AudioRuntime::Handle handle;
        float volume;
        bool loop;
        AudioRuntime::Voice voice;
    };
    const Level* level_ = nullptr;
    const Sound* activeAudioSource(ecs::Entity entity) const;
    std::map<ecs::Entity,Animation> animations_;
    std::map<ecs::Entity,Sound> sounds_;
    std::set<std::string> failed_;
    std::vector<NodeAnimationFrame> frames_;
    std::vector<std::string> errors_;
    std::uint64_t revision_=0,starts_=0;
    std::uint64_t mixedFrames_ = 0;
    double frameRemainder_ = 0;
    double energy_=0;
};
}
