#include "runtime/camera/CameraService.hpp"
#include "render/ReferenceCameraView.hpp"
#include "runtime/PhysicsWorld.hpp"
#include "runtime/PreviousTransformSnapshot.hpp"
#include "runtime/physics/MovementBlackboard.hpp"

#include <cmath>
#include <utility>

namespace azurerender {
namespace {
CameraService::Vector interpolate(CameraService::Vector a, const CameraService::Vector& b, float alpha) {
    for (unsigned i = 0; i < a.size(); ++i) a[i] += (b[i] - a[i]) * alpha;
    return a;
}
} // namespace

void CameraService::setReferenceViews(ReferenceCameraViews views) {
    if (views.size() > 64) throw std::invalid_argument("Runtime reference camera collection exceeds 64 views");
    for (const auto& [name, view] : views) {
        if (name.empty() || name.size() > 64) throw std::invalid_argument("Invalid runtime reference camera name");
        (void)PreparedReferenceCameraView(view);
    }
    views_ = std::move(views);
}

void CameraService::deactivate() noexcept {
    if (active_) {
        yaw_ = 0;
        camera_ = ThirdPersonCamera{};
        capture();
    }
    active_ = false;
    followActor_ = ecs::kInvalidEntity;
}

void CameraService::capture() {
    previousFovIncrease_ = camera_.fovIncrease();
    previousPosition_ = camera_.position();
    previousTarget_ = camera_.target();
}

void CameraService::onStepBegin(RuntimeLifecycle&, double) {
    if (active_) capture();
}

void CameraService::input(float x, float y, float scroll) {
    if (!active_) return;
    camera_.orbit(x, y, settings_);
    camera_.zoom(scroll, settings_);
    yaw_ = camera_.yaw();
}

void CameraService::activate(const game::ThirdPersonCamera& settings, Vector aim) {
    camera_.reset(aim, settings);
    settings_ = settings;
    active_ = true;
    followActor_ = ecs::kInvalidEntity;
    yaw_ = camera_.yaw();
    capture();
}

void CameraService::update(RuntimeLifecycle& runtime, const PhysicsWorld* physics, Vector aim,
                           double dt, ecs::Entity ignored) {
    if (!active_) return;
    const auto* actor = runtime.world().tryGet<game::Character>(ignored);
    followActor_ = ignored;
    float sprint = 0;
    if (actor && actor->speed > 0 && actor->sprintMultiplier > 1) {
        if (const auto* sample = runtime.world().tryGet<game::MovementBlackboard>(ignored)) {
            sprint = (std::hypot(sample->velocity[0], sample->velocity[2]) / actor->speed - 1)
                     / (actor->sprintMultiplier - 1);
        }
    }
    camera_.update(aim, settings_, static_cast<float>(dt), [&](auto origin, auto delta, float radius) {
        if (!physics) return 1.F;
        const auto hit = physics->sphereSweep(origin, delta, radius, ignored, SweepTriangleFaces::Both);
        return hit ? hit->fraction : 1.F;
    }, actor, sprint);
    if (dt == 0) capture();
}

CameraService::Vector CameraService::position(float alpha) const {
    return interpolate(previousPosition_, camera_.position(), alpha);
}
CameraService::Vector CameraService::target(float alpha) const {
    return interpolate(previousTarget_, camera_.target(), alpha);
}

GameCameraSelection CameraService::select(RuntimeLifecycle& runtime, const scene::SceneDescription& scene,
        const PhysicsWorld* physics, const PreviousTransformSnapshot& history, float alpha) const {
    auto selected = resolveGameCamera(runtime, scene, views_);
    if (selected.view || !active_ || selected.referenceRejected) return selected;
    CameraViewDescriptor view;
    view.position = position(alpha);
    view.target = target(alpha);
    view.fov += previousFovIncrease_ + (camera_.fovIncrease() - previousFovIncrease_) * alpha;
    if (settings_.fadeFar > 0 || settings_.recoveryResponse > 0) {
        const auto* actor = runtime.world().tryGet<game::Character>(followActor_);
        const auto* transform = runtime.world().tryGet<ecs::TransformComponent>(followActor_);
        if (actor && transform) {
            const auto node = runtime.nodeId(followActor_);
            auto anchor = transform->translation;
            if (const auto* previous = history.find(node))
                anchor = interpolate(previous->translation, anchor, alpha);
            if (physics) {
                const auto ray = internal::subtract(view.position, view.target);
                if (const auto hit = physics->sphereSweep(view.target, ray, settings_.collisionRadius,
                                                           followActor_, SweepTriangleFaces::Both)) {
                    const float length = internal::vectorLength(ray);
                    if (length > .001F) view.position = internal::addVectors(view.target, internal::scaleVector(
                        ray, std::max(.001F / length, hit->fraction - .03F / length)));
                }
            }
            selected.targetOpacity = ThirdPersonCamera::opacity(view.position, anchor, *actor, settings_);
            if (selected.targetOpacity < 1) selected.fadingTarget = node;
        }
    }
    selected.view = view;
    selected.node = "follow-camera";
    selected.diagnostic.clear();
    return selected;
}
} // namespace azurerender
