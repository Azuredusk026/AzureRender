#pragma once

#include "ecs/Entity.hpp"
#include "runtime/IRuntimeService.hpp"
#include "runtime/ThirdPersonCamera.hpp"
#include "runtime/camera/GameCameraService.hpp"

namespace azurerender {
class PreviousTransformSnapshot;
class PhysicsWorld;

// A game needs this service only for calibrated views, an orbit or a follow rig.
// Ordinary authored camera selection stays independent of the controller.
class CameraService final : public IRuntimeService {
public:
    using Vector = ThirdPersonCamera::Vector;
    ThirdPersonCamera& controller() noexcept { return camera_; }
    bool active() const noexcept { return active_; }
    void deactivate() noexcept;
    void setYaw(float yaw) noexcept { yaw_ = yaw; }
    float yaw() const noexcept { return yaw_; }
    void setReferenceViews(ReferenceCameraViews views);
    void input(float x, float y, float scroll);
    void activate(const game::ThirdPersonCamera& settings, Vector target);
    void update(RuntimeLifecycle& runtime, const PhysicsWorld* physics, Vector target,
                double dt, ecs::Entity ignored);
    [[nodiscard]] Vector position(float alpha) const;
    [[nodiscard]] Vector target(float alpha) const;
    [[nodiscard]] GameCameraSelection select(RuntimeLifecycle& runtime,
        const scene::SceneDescription& scene, const PhysicsWorld* physics,
        const PreviousTransformSnapshot& history, float alpha) const;
    void onSceneChanged(RuntimeLifecycle&) override { deactivate(); }
    void onStepBegin(RuntimeLifecycle&, double) override;

private:
    void capture();
    ReferenceCameraViews views_;
    ThirdPersonCamera camera_;
    game::ThirdPersonCamera settings_;
    float yaw_ = 0;
    bool active_ = false;
    Vector previousPosition_{}, previousTarget_{};
    float previousFovIncrease_ = 0;
    ecs::Entity followActor_ = ecs::kInvalidEntity;
};
} // namespace azurerender
