#pragma once

#include "runtime/InputActions.hpp"
#include "runtime/InteractionRuntime.hpp"
#include "runtime/PreviousTransformSnapshot.hpp"
#include "runtime/RuntimeServiceRegistry.hpp"
#include "runtime/SystemRegistry.hpp"
#include "runtime/ThirdPersonCamera.hpp"
#include "runtime/camera/GameCameraService.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
class RuntimeSceneSnapshotCache;

class GameRuntime {
public:
    explicit GameRuntime(RuntimeLifecycle& runtime);
    GameRuntime(RuntimeLifecycle& runtime, const SystemRegistry& registry, const nlohmann::json& config);
    ~GameRuntime();

    RuntimeServiceRegistry& services() noexcept { return services_; }
    const RuntimeServiceRegistry& services() const noexcept { return services_; }
    InputActions& input() noexcept { return input_; }
    double advance(double delta);
    void setBeforeStep(std::function<void(double)> handler) { beforeStep_ = std::move(handler); }
    double simulationMilliseconds() const noexcept { return simulationMilliseconds_; }
    const std::vector<double>& lastStepSamples() const noexcept { return lastStepSamples_; }
    double presentationSeconds() const { return steps_ ? (double(steps_ - 1) + renderAlpha()) / 60. : 0.; }
    std::uint64_t steps() const noexcept { return steps_; }
    void requestPlayerExit() noexcept { playerExitRequested_ = true; }
    bool takePlayerExitRequest() noexcept { return std::exchange(playerExitRequested_, false); }
    SceneDocument renderScene();
    void renderScene(SceneDocument& scene);
    void renderScene(SceneDocument& scene, RuntimeSceneSnapshotCache& snapshots);

    // Compatibility entry points for the optional services. Hosts can also
    // mount, query and release the same instances directly via services().
    std::string localDateTime() const;
    bool localDateTimePinned() const noexcept;
    void pinLocalDateTime(std::string stamp);
    void useSystemDateTime() noexcept;

    PhysicsWorld& physics();
    void setEventHandler(std::function<void(const PhysicsEvent&)> handler);
    void move(ecs::Entity entity, CharacterMotion motion);
    void stageMotion(ecs::Entity entity, CharacterMotion motion);
    const std::map<ecs::Entity, CharacterMotion>& motions() const;
    void physicsEvents(std::vector<PhysicsEvent> events);

    void setInteractionHandler(std::function<void(const InteractionTarget&)> handler);
    const std::optional<InteractionTarget>& interactionTarget() const;
    void setInteractionPolicy(InteractionPolicy policy);
    void selectInteraction(ecs::Entity actor, const std::string& action);

    ThirdPersonCamera& camera();
    void setCameraYaw(float yaw);
    float cameraYaw() const;
    void activateCamera(const game::ThirdPersonCamera& settings, std::array<float,3> target);
    void activateFollowCamera(const game::ThirdPersonCamera& settings, std::array<float,3> target, ecs::Entity actor);
    void deactivateCamera();
    void updateCamera(std::array<float,3> target, double dt, ecs::Entity ignored = ecs::kInvalidEntity);
    bool hasCamera() const;
    void cameraInput(float x, float y, float scroll);
    void setReferenceViews(ReferenceCameraViews views);
    GameCameraSelection renderCamera();
    GameCameraSelection renderCamera(const SceneDocument& scene);
    GameCameraSelection renderCamera(const scene::SceneDescription& scene);
    std::array<float,3> renderCameraPosition() const;
    std::array<float,3> renderCameraTarget() const;

private:
    RuntimeSystemContext systemContext();
    void synchronizeSystemScene();
    float renderAlpha() const;
    void interpolateScene(SceneDocument& scene) const;

    RuntimeLifecycle& runtime_;
    InputActions input_;
    RuntimeServiceRegistry services_{runtime_};
    std::vector<std::unique_ptr<IRuntimeSystem>> systems_;
    std::function<void(double)> beforeStep_;
    PreviousTransformSnapshot previousTransforms_;
    std::vector<double> lastStepSamples_;
    double simulationMilliseconds_ = 0;
    double accumulator_ = 0;
    std::uint64_t steps_ = 0;
    std::uint64_t sceneRevision_ = 0;
    bool sceneReady_ = false;
    bool interpolationReady_ = false;
    bool playerExitRequested_ = false;
};
} // namespace azurerender
