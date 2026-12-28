#include "scene/SceneDescription.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/GameComponents.hpp"
#include "runtime/physics/MovementBlackboard.hpp"
#include "scene/MaterialEmission.hpp"
#include <chrono>
#include <ctime>
#include <stdexcept>
#include <utility>
namespace azurerender {
namespace {
// Level projections are immutable. Only republish a changed control, retaining
// unrelated render components and all snapshots still owned by recording jobs.
void synchronizeEmission(RuntimeLifecycle& runtime, SceneDocument& frame) {
    using Control = scene::MaterialEmission;
    const auto& world = runtime.world();
    const auto* controls = world.findComponentArray<Control>();
    if (!controls) return;
    std::map<std::string, ecs::Entity> owners;
    for (const auto entity : controls->entities()) {
        auto id = runtime.nodeId(entity);
        if (!id.empty()) owners.emplace(std::move(id), entity);
    }
    for (auto& node : frame.nodes) {
        auto& fields = node.renderComponents;
        const auto* stored = fields ? fields->get<Control>() : nullptr;
        const auto owner = owners.find(node.id);
        const auto* live = owner == owners.end() ? nullptr : controls->tryGet(owner->second);
        if ((!live && !stored) || (live && stored && live->gain == stored->gain &&
            live->slot == stored->slot && live->targetNode == stored->targetNode)) continue;
        auto next = fields ? std::make_shared<scene::RenderComponentSet>(*fields)
                           : std::make_shared<scene::RenderComponentSet>();
        if (live) {
            next->values[Control::kTypeId] = *live;
            next->envelopes[Control::kTypeId] =
                runtimeComponentRegistry().encode(Control::kTypeId, world, owner->second);
        } else {
            next->values.erase(Control::kTypeId);
            next->envelopes.erase(Control::kTypeId);
        }
        fields = std::move(next);
    }
}
} // namespace

std::string GameRuntime::localDateTime() const {
    if (localDateTimePinned()) return localStamp_;
    const auto now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &now) != 0) throw std::runtime_error("Local date unavailable");
#else
    if (!localtime_r(&now, &local)) throw std::runtime_error("Local date unavailable");
#endif
    char value[15]{};
    if (std::strftime(value, sizeof(value), "%Y%m%d%H%M%S", &local) != 14)
        throw std::runtime_error("Local date cannot be represented");
    return value;
}

void GameRuntime::pinLocalDateTime(std::string stamp) {
    if (stamp.size() != 14 || stamp.find_first_not_of("0123456789") != std::string::npos)
        throw std::invalid_argument("Expected local date and time as YYYYMMDDhhmmss");
    const int year = std::stoi(stamp.substr(0, 4));
    const int month = std::stoi(stamp.substr(4, 2));
    const int day = std::stoi(stamp.substr(6, 2));
    const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const int days[] = {0, 31, leap ? 29 : 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (!year || !month || month > 12 || !day || day > days[month] ||
        std::stoi(stamp.substr(8, 2)) > 23 || std::stoi(stamp.substr(10, 2)) > 59 ||
        std::stoi(stamp.substr(12, 2)) > 59)
        throw std::invalid_argument("Invalid local calendar value");
    localStamp_ = std::move(stamp);
}

RuntimeSystemContext GameRuntime::systemContext() { return {runtime_,input_,physics_,*this,1.0/60.0}; }
GameRuntime::GameRuntime(RuntimeLifecycle& runtime):runtime_(runtime) {}
GameRuntime::GameRuntime(RuntimeLifecycle& runtime,const SystemRegistry& registry,const nlohmann::json& config):runtime_(runtime) {
    if(!config.is_object() || !config.contains("schemaVersion") || !config.at("schemaVersion").is_number_integer() || config.at("schemaVersion")!=1)
        throw std::invalid_argument("Unsupported runtime configuration");
    for(const auto& item:config.items())if(item.key()!="schemaVersion"&&item.key()!="input"&&item.key()!="systems")
        throw std::invalid_argument("Unknown runtime configuration field: " + item.key());
    input_.configure(config.at("input"));
    const auto& descriptions=config.at("systems");
    if(!descriptions.is_array() || descriptions.size()>128)throw std::invalid_argument("Invalid system list");
    std::set<std::string> ids;
    for(const auto& description:descriptions) {
        if(!description.is_object())throw std::invalid_argument("Invalid system descriptor");
        for(const auto& item:description.items())if(item.key()!="id"&&item.key()!="config")throw std::invalid_argument("Unknown system descriptor field");
        const auto id=description.at("id").get<std::string>();
        if(!ids.insert(id).second)throw std::invalid_argument("Duplicate system instance: " + id);
        systems_.push_back(registry.create(id,description.value("config",nlohmann::json::object())));
    }
    auto context=systemContext();std::size_t initialized=0;
    try { for(auto& system:systems_) { ++initialized; system->initialize(context); } }
    catch(...) { while(initialized)systems_[--initialized]->shutdown(context);throw; }
}
GameRuntime::~GameRuntime() {
    auto context=systemContext();for(auto it=systems_.rbegin();it!=systems_.rend();++it)(*it)->shutdown(context);
}
void GameRuntime::synchronizeSystemScene() {
    previousTransforms_.clear();interpolationReady_=false;
    if(sceneReady_)input_.release();
    sceneReady_=true;hasCamera_=false;interactions_.reset();sceneRevision_=runtime_.sceneRevision();
    auto context=systemContext();for(auto& system:systems_)system->sceneChanged(context);
}

double GameRuntime::advance(double delta) {
    lastStepSamples_.clear();
    if (!std::isfinite(delta) || delta < 0) throw std::invalid_argument("Invalid game frame delta");
    constexpr double fixed = 1.0 / 60.0;
    if (runtime_.state() == RuntimeLifecycle::State::Paused) {
        accumulator_ = 0;
        if (!runtime_.stepPending()) { input_.release(); return 0; }
        delta = fixed;
    }
    if (runtime_.state() != RuntimeLifecycle::State::Running && runtime_.state() != RuntimeLifecycle::State::Paused) return 0;
    if(!sceneReady_ || sceneRevision_!=runtime_.sceneRevision()) {
        accumulator_=0;synchronizeSystemScene();
    }
    accumulator_ += std::min(delta, 0.25);
    double simulated = 0;
    for (unsigned count = 0; accumulator_ + 1e-12 >= fixed && count < 15; ++count) {
        const auto start = std::chrono::steady_clock::now();
        const auto elapsed = runtime_.beginFrame(fixed);
        if(sceneRevision_!=runtime_.sceneRevision())synchronizeSystemScene();
        if (!elapsed) { accumulator_=0; break; }
        previousTransforms_.capture(runtime_);
        previousFovIncrease_=camera_.fovIncrease();
        previousCameraPosition_=camera_.position();previousCameraTarget_=camera_.target();interpolationReady_=true;
        motions_.clear();
        if (beforeStep_) beforeStep_(fixed);
        events_.clear();
        auto context=systemContext(); for(auto& system:systems_)system->fixedStep(context);
        for (const auto& event : events_) if (eventHandler_) eventHandler_(event);
        input_.endStep(); accumulator_ -= fixed; simulated += fixed; ++steps_;
        const double stepMilliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        simulationMilliseconds_+=stepMilliseconds;lastStepSamples_.push_back(stepMilliseconds);
    }
    return simulated;
}
void GameRuntime::cameraInput(float x,float y,float scroll) {
    if(!hasCamera_||!input_.focused()||runtime_.state()!=RuntimeLifecycle::State::Running)return;
    camera_.orbit(x,y,cameraSettings_);camera_.zoom(scroll,cameraSettings_);cameraYaw_=camera_.yaw();
}
void GameRuntime::activateCamera(const game::ThirdPersonCamera& settings,std::array<float,3> target) {
    followActor_=ecs::kInvalidEntity;
    previousFovIncrease_=0;
    cameraSettings_=settings;camera_.reset(target,settings);hasCamera_=true;cameraYaw_=camera_.yaw();
}
void GameRuntime::activateFollowCamera(const game::ThirdPersonCamera& settings,
                                    std::array<float,3> target, ecs::Entity actor) {
    physics_.prepareSceneQueries(runtime_);
    activateCamera(settings,target);
    updateCamera(target,0,actor);
}
void GameRuntime::updateCamera(std::array<float,3> target,double dt,ecs::Entity ignored) {
    if(!hasCamera_)return;
    const auto* followActor=runtime_.world().tryGet<game::Character>(ignored);
    followActor_=ignored;
    float sprint=0;
    if (followActor && followActor->speed>0 && followActor->sprintMultiplier>1) {
        if (const auto* sample=runtime_.world().tryGet<game::MovementBlackboard>(ignored)) {
            sprint=(std::hypot(sample->velocity[0],sample->velocity[2])/followActor->speed-1)
                  /(followActor->sprintMultiplier-1);
        }
    }
    camera_.update(target,cameraSettings_,static_cast<float>(dt),[&](auto origin,auto displacement,float radius) {
        const auto hit = physics_.sphereSweep(origin, displacement, radius, ignored, SweepTriangleFaces::Both);
        return hit ? hit->fraction : 1.0F;
    },followActor,sprint);
}
void GameRuntime::selectInteraction(ecs::Entity actor,const std::string& action) {
    const auto target=interactions_.select(runtime_,physics_,actor);
    if(target&&input_.pressed(action)&&interactionHandler_)interactionHandler_(*target);
}
float GameRuntime::renderAlpha() const {
    return runtime_.state()==RuntimeLifecycle::State::Running&&interpolationReady_
        ? static_cast<float>(std::clamp(accumulator_*60,0.0,1.0)):1;
}
SceneDocument GameRuntime::renderScene() {
    SceneDocument scene;
    renderScene(scene);
    return scene;
}
void GameRuntime::renderScene(SceneDocument& scene) {
    runtime_.snapshotScene(scene);interpolateScene(scene);
}
void GameRuntime::renderScene(SceneDocument& scene,RuntimeSceneSnapshotCache& snapshots) {
    runtime_.snapshotScene(scene,snapshots);interpolateScene(scene);
}
void GameRuntime::interpolateScene(SceneDocument& scene) const {
    synchronizeEmission(runtime_, scene);
    const float alpha=renderAlpha();
    if(alpha>=1.0F)return;
    for(auto& node:scene.nodes){const auto* previous=previousTransforms_.find(node.id);if(!previous)continue;
        if(previous->translation!=node.translation){
            for(unsigned axis=0;axis<3;++axis)
                node.translation[axis]=previous->translation[axis]+(node.translation[axis]-previous->translation[axis])*alpha;
        }
        if(previous->rotation!=node.rotation){
            for(unsigned axis=0;axis<3;++axis)
                node.rotation[axis]=previous->rotation[axis]+std::remainder(node.rotation[axis]-previous->rotation[axis],360.0F)*alpha;
        }
    }
}
GameCameraSelection GameRuntime::renderCamera(){
    return renderCamera(renderScene());
}
void GameRuntime::setReferenceViews(ReferenceCameraViews views){
    if(views.size()>64)throw std::invalid_argument("Runtime reference camera collection exceeds64 views");
    for(const auto& [name,view]:views){if(name.empty()||name.size()>64)throw std::invalid_argument("Invalid runtime reference camera name");(void)PreparedReferenceCameraView(view);}
    referenceViews_=std::move(views);
}
GameCameraSelection GameRuntime::renderCamera(const SceneDocument& scene){
    return renderCamera(scene.renderDescription());
}
GameCameraSelection GameRuntime::renderCamera(const scene::SceneDescription& scene){
    auto selected=resolveGameCamera(runtime_,scene,referenceViews_);
    if(!selected.view&&hasCamera_&&!selected.referenceRejected){
        CameraViewDescriptor view;view.position=renderCameraPosition();view.target=renderCameraTarget();
        view.fov+=previousFovIncrease_+(camera_.fovIncrease()-previousFovIncrease_)*renderAlpha();
        if (cameraSettings_.fadeFar>0 || cameraSettings_.recoveryResponse>0) {
            const auto* actor=runtime_.world().tryGet<game::Character>(followActor_);
            const auto* transform=runtime_.world().tryGet<ecs::TransformComponent>(followActor_);
            if (actor && transform) {
                const auto node=runtime_.nodeId(followActor_);
                auto anchor=transform->translation;
                if (const auto* previous=previousTransforms_.find(node))
                    for (unsigned i=0;i<3;++i)
                        anchor[i]=previous->translation[i]+(anchor[i]-previous->translation[i])*renderAlpha();
                const auto ray=internal::subtract(view.position,view.target);
                if (const auto hit=physics_.sphereSweep(view.target,ray,cameraSettings_.collisionRadius,
                                                        followActor_,SweepTriangleFaces::Both)) {
                    const float length=internal::vectorLength(ray);
                    if (length>.001F) view.position=internal::addVectors(view.target,internal::scaleVector(ray,
                        std::max(.001F/length,hit->fraction-.03F/length)));
                }
                selected.targetOpacity=ThirdPersonCamera::opacity(view.position,anchor,*actor,cameraSettings_);
                if (selected.targetOpacity<1) selected.fadingTarget=node;
            }
        }
        selected.view=view;selected.node="follow-camera";selected.diagnostic.clear();
    }
    return selected;
}
std::array<float,3> GameRuntime::renderCameraPosition() const {
    auto position=camera_.position();const float alpha=renderAlpha();
    for(unsigned axis=0;axis<3;++axis)position[axis]=previousCameraPosition_[axis]+(position[axis]-previousCameraPosition_[axis])*alpha;
    return position;
}
std::array<float,3> GameRuntime::renderCameraTarget() const {
    auto target=camera_.target();const float alpha=renderAlpha();
    for(unsigned axis=0;axis<3;++axis)target[axis]=previousCameraTarget_[axis]+(target[axis]-previousCameraTarget_[axis])*alpha;
    return target;
}

}
