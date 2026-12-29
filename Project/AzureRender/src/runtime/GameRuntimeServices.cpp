#include "runtime/GameRuntime.hpp"
#include "runtime/SessionCalendar.hpp"
#include "runtime/camera/CameraService.hpp"
#include "runtime/physics/PhysicsService.hpp"
#include "scene/SceneDescription.hpp"

namespace azurerender {
// Existing hosts call these domain operations directly. A read that has a
// well-defined empty value must not opt the session into an unused service.
std::string GameRuntime::localDateTime() const {
    const auto* calendar = services_.find<SessionCalendar>();
    return calendar ? calendar->localDateTime() : SessionCalendar::systemDateTime();
}

bool GameRuntime::localDateTimePinned() const noexcept {
    const auto* calendar = services_.find<SessionCalendar>();
    return calendar && calendar->pinned();
}

void GameRuntime::pinLocalDateTime(std::string stamp) {
    if (auto* calendar = services_.find<SessionCalendar>()) {
        calendar->pin(std::move(stamp));
        return;
    }
    services_.mount<SessionCalendar>(std::move(stamp));
}

void GameRuntime::useSystemDateTime() noexcept {
    if (auto* calendar = services_.find<SessionCalendar>()) calendar->useSystemDateTime();
}

PhysicsWorld& GameRuntime::physics() {
    return services_.ensure<PhysicsService>().world();
}

void GameRuntime::move(ecs::Entity entity, CharacterMotion motion) {
    services_.ensure<PhysicsService>().move(entity, motion);
}

void GameRuntime::stageMotion(ecs::Entity entity, CharacterMotion motion) {
    services_.ensure<PhysicsService>().stage(entity, motion);
}

const PhysicsService::Motions& GameRuntime::motions() const {
    static const PhysicsService::Motions empty;
    const auto* physics = services_.find<PhysicsService>();
    return physics ? physics->motions() : empty;
}

void GameRuntime::physicsEvents(std::vector<PhysicsEvent> events) {
    if (!events.empty() || services_.find<PhysicsService>())
        services_.ensure<PhysicsService>().publish(std::move(events));
}

void GameRuntime::setEventHandler(std::function<void(const PhysicsEvent&)> handler) {
    if (handler || services_.find<PhysicsService>())
        services_.ensure<PhysicsService>().listen(std::move(handler));
}

void GameRuntime::setInteractionPolicy(InteractionPolicy policy) {
    if (policy || services_.find<InteractionRuntime>())
        services_.ensure<InteractionRuntime>().setPolicy(std::move(policy));
}

void GameRuntime::setInteractionHandler(std::function<void(const InteractionTarget&)> handler) {
    if (handler || services_.find<InteractionRuntime>())
        services_.ensure<InteractionRuntime>().listen(std::move(handler));
}

void GameRuntime::selectInteraction(ecs::Entity actor, const std::string& action) {
    auto& service = services_.ensure<InteractionRuntime>();
    if (service.select(runtime_, PhysicsAccess(services_).find(), actor) && input_.pressed(action))
        service.trigger();
}

const std::optional<InteractionTarget>& GameRuntime::interactionTarget() const {
    static const std::optional<InteractionTarget> none;
    const auto* service = services_.find<InteractionRuntime>();
    return service ? service->target() : none;
}

ThirdPersonCamera& GameRuntime::camera() {
    return services_.ensure<CameraService>().controller();
}

float GameRuntime::cameraYaw() const {
    const auto* camera = services_.find<CameraService>();
    return camera ? camera->yaw() : 0.F;
}

void GameRuntime::setCameraYaw(float yaw) {
    services_.ensure<CameraService>().setYaw(yaw);
}

bool GameRuntime::hasCamera() const {
    const auto* camera = services_.find<CameraService>();
    return camera && camera->active();
}

void GameRuntime::deactivateCamera() {
    if (auto* camera = services_.find<CameraService>()) camera->deactivate();
}

void GameRuntime::cameraInput(float x, float y, float scroll) {
    if (!input_.focused() || runtime_.state() != RuntimeLifecycle::State::Running) return;
    if (auto* camera = services_.find<CameraService>()) camera->input(x, y, scroll);
}

void GameRuntime::activateCamera(const game::ThirdPersonCamera& settings, std::array<float,3> target) {
    services_.ensure<CameraService>().activate(settings, target);
}

void GameRuntime::activateFollowCamera(const game::ThirdPersonCamera& settings,
                                       std::array<float,3> target, ecs::Entity actor) {
    physics().prepareSceneQueries(runtime_);
    activateCamera(settings, target);
    updateCamera(target, 0, actor);
}

void GameRuntime::updateCamera(std::array<float,3> target, double dt, ecs::Entity ignored) {
    if (auto* camera = services_.find<CameraService>())
        camera->update(runtime_, PhysicsAccess(services_).find(), target, dt, ignored);
}

void GameRuntime::setReferenceViews(ReferenceCameraViews views) {
    if (!views.empty() || services_.find<CameraService>())
        services_.ensure<CameraService>().setReferenceViews(std::move(views));
}

GameCameraSelection GameRuntime::renderCamera() {
    return renderCamera(renderScene());
}

GameCameraSelection GameRuntime::renderCamera(const SceneDocument& scene) {
    return renderCamera(scene.renderDescription());
}

GameCameraSelection GameRuntime::renderCamera(const scene::SceneDescription& scene) {
    const auto* camera = services_.find<CameraService>();
    if (!camera) return resolveGameCamera(runtime_, scene);
    return camera->select(runtime_, scene, PhysicsAccess(services_).find(), previousTransforms_, renderAlpha());
}

std::array<float,3> GameRuntime::renderCameraPosition() const {
    const auto* camera = services_.find<CameraService>();
    return camera ? camera->position(renderAlpha()) : std::array<float,3>{};
}

std::array<float,3> GameRuntime::renderCameraTarget() const {
    const auto* camera = services_.find<CameraService>();
    return camera ? camera->target(renderAlpha()) : std::array<float,3>{};
}
} // namespace azurerender
