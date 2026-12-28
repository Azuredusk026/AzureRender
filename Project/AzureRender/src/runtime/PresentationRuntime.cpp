#include "runtime/PresentationRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/MovementAnimationBinding.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "animation/ExpressionPose.hpp"
#include "animation/PosePostProcessStack.hpp"
#include "scene/SceneDescription.hpp"
#include <fstream>

namespace azurerender {
using internal::Matrix4;

PresentationRuntime::PresentationRuntime(RuntimeLifecycle& runtime,AssetDatabase& assets,bool device):runtime_(runtime),assets_(assets),audio_(device){}
PresentationRuntime::~PresentationRuntime()=default;
PresentationRuntime::PresentationRuntime(RuntimeLifecycle& runtime, LevelSession& levels, bool device)
    : PresentationRuntime(runtime, levels.assets(), device) {
    level_ = &levels.current();
}

namespace {
Matrix4 resolveSingleNodeWorldTransform(const scene::SceneDescription& scene, std::size_t nodeIndex) {
    std::vector<std::size_t> chain;
    std::size_t current = nodeIndex;
    for (std::size_t depth = 0; depth < scene.nodes.size(); ++depth) {
        chain.push_back(current);
        const auto& parentId = scene.nodes[current].parentId;
        if (parentId.empty()) break;
        const auto parentIt = std::find_if(scene.nodes.begin(), scene.nodes.end(),
            [&](const auto& candidate) { return candidate.id == parentId; });
        if (parentIt == scene.nodes.end()) break;
        const auto parentIdx = static_cast<std::size_t>(parentIt - scene.nodes.begin());
        if (std::find(chain.begin(), chain.end(), parentIdx) != chain.end())
            throw std::runtime_error("Scene transform hierarchy contains a cycle");
        current = parentIdx;
    }
    Matrix4 world = scene::identityMatrix();
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        const auto& n = scene.nodes[*it];
        world = internal::multiply(world, scene::composeTrs(n.translation, n.rotation, n.scale));
    }
    return world;
}
}


void PresentationRuntime::reportFailure(const std::string& key, const std::exception& error) {
    if (failed_.insert(key).second) {
        errors_.push_back(error.what());
        RuntimeDiagnostics::instance().warning("presentation",error.what());
    }
}

void PresentationRuntime::synchronize() {
    if (revision_ != runtime_.sceneRevision()) {
        for (const auto& sound : sounds_) audio_.release(sound.second.handle);
        sounds_.clear();
        animations_.clear();
        failed_.clear();
        revision_ = runtime_.sceneRevision();
    }
    for (auto it = animations_.begin(); it != animations_.end();) {
        auto* value = runtime_.world().tryGet<game::Animator>(it->first);
        if (!value || !value->enabled || value->asset != it->second.asset ||
            runtime_.nodeId(it->first) != it->second.node)
            it = animations_.erase(it);
        else ++it;
    }
    // All newly bound skins observe the same scene revision in this update.
    std::optional<SceneDocument> bindings;
    runtime_.world().each<game::Animator>([&](auto entity, auto& value) {
        const auto key = "anim:" + runtime_.nodeId(entity) + value.asset;
        if (!value.enabled || value.asset.empty() || animations_.count(entity) || failed_.count(key)) return;
        try {
            std::ifstream file(assets_.resolveReference(value.asset));
            const auto graph = nlohmann::json::parse(file);
            auto machine = AnimationStateMachine::parse(graph);
            machine.select(value.state);
            std::shared_ptr<const LoadedAsset> mesh;
            std::string meshPath;
            if (!machine.clipLayers().empty()) {
                if (!bindings) bindings = runtime_.snapshotScene();
                const auto& scene = *bindings;
                const auto id = runtime_.nodeId(entity);
                const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                    [&](const auto& candidate) { return candidate.id == id; });
                if (node == scene.nodes.end()) throw std::invalid_argument("Clip layers require a scene node");
                const auto model = std::find_if(scene.resources.begin(), scene.resources.end(),
                    [&](const auto& resource) { return resource.id == node->resourceId; });
                if (model == scene.resources.end()) throw std::invalid_argument("Clip layers require a bound model");
                meshPath = model->path.u8string();
                mesh = resolveAnimationMesh(level_, model->path);
                machine.bindLayerModel(*mesh);
            }
            bindMovementParameters(machine,runtime_.world(),entity);
            if (machine.advance(value.startTime, 1, 0.)) value.state = machine.state();
            if (value.startTime > 0) machine.takeEvents();
            std::optional<std::uint32_t> idle;
            if (machine.locomotionProfile())
                idle = machine.locomotionProfile()->samples.front().clip;
            auto post = std::make_unique<PosePostProcessStack>(graph,idle);
            if (!post->active()) post.reset();
            animations_.emplace(entity,Animation{value.asset,value.state,runtime_.nodeId(entity),
                std::move(machine),std::move(post),std::move(meshPath),std::move(mesh)});
        } catch (const std::exception& error) {
            reportFailure(key,error);
        }
    });
    synchronizeAudio();
}

AnimationStateMachine& PresentationRuntime::requireAnimator(ecs::Entity entity) {
    const auto* animator = runtime_.world().tryGet<game::Animator>(entity);
    auto it = animations_.find(entity);
    if (revision_ != runtime_.sceneRevision() || it == animations_.end() || !animator ||
        !animator->enabled || it->second.asset != animator->asset || it->second.node != runtime_.nodeId(entity)) {
        synchronize();
        it = animations_.find(entity);
    }
    if (it == animations_.end() || !it->second.machine.usesGraph())
        throw std::invalid_argument("Animation parameters require an enabled v6 or v7 animator");
    return it->second.machine;
}

void PresentationRuntime::setAnimationParameters(ecs::Entity entity, const nlohmann::json& parameters,
                                                  const std::string& expectedType) {
    auto& machine = requireAnimator(entity);
    if (!expectedType.empty()) {
        for (const auto& [name, value] : parameters.items())
            if (!machine.parameterMatches(name,expectedType))
                throw std::invalid_argument("Animation parameter declaration mismatch: " + name);
    }
    machine.setParameters(parameters);
}

void PresentationRuntime::playAnimationState(ecs::Entity entity, const std::string& state,
                                             const nlohmann::json& parameters) {
    auto& machine = requireAnimator(entity);
    machine.playFromStart(state, parameters);
    // Keep the component and its last synchronized value in lockstep so
    // the next presentation update does not request a second transition.
    animations_.at(entity).state = state;
    runtime_.world().tryGet<game::Animator>(entity)->state = state;
}

void PresentationRuntime::setLinkedAnimationParameters(
        const std::vector<ecs::Entity>& entities, const nlohmann::json& parameters) {
    std::vector<std::reference_wrapper<AnimationStateMachine>> group;
    group.reserve(entities.size());
    for (const auto id : entities) group.emplace_back(requireAnimator(id));
    AnimationStateMachine::setLinkedParameters(group, parameters);
}

void PresentationRuntime::update(double delta) {
    if (!std::isfinite(delta) || delta < 0) throw std::invalid_argument("Invalid presentation delta");
    synchronize();
    frames_.clear();
    for (auto& [entity, animation] : animations_) {
        auto& value = *runtime_.world().tryGet<game::Animator>(entity);
        auto& machine = animation.machine;
        try {
            if (value.state != animation.state) {
                machine.select(value.state,(machine.usesGraph() || value.locomotion) ? value.crossfade : 0);
                animation.state = value.state;
            }
            bindMovementParameters(machine,runtime_.world(),entity);
            const auto speed = value.locomotion ? std::optional<double>{value.locomotionSpeed} : std::nullopt;
            if (machine.advance(delta,value.playbackRate,speed)) value.state = animation.state = machine.state();
            NodeAnimationFrame frame{animation.node,machine.clip(),machine.time(),machine.loop(),
                machine.previousClip(),machine.previousTime(),machine.blend(),machine.previousLoop(),
                {value.morph0,value.morph1}};
            frame.morphOverrides = morphOverridesFromJson(value.morphOverrides);
            std::optional<nlohmann::json> expression;
            const nlohmann::json* layerTimes = nullptr;
            if (!value.expression.empty()) {
                expression.emplace(nlohmann::json::parse(value.expression));
                if (const auto found = expression->find("clipLayerTimes"); found != expression->end())
                    layerTimes = &*found;
            }
            if (!machine.clipLayers().empty())
                frame.clipLayers = machine.presentationClipLayers(layerTimes);
            frame.samples = machine.samples();
            if (machine.reportsDominantSample()) {
                const auto dominant = std::max_element(frame.samples.begin(),frame.samples.end(),
                    [](const auto& a, const auto& b){return a.weight < b.weight;});
                frame.clip = dominant->clip;
                frame.time = dominant->time;
                frame.loop = dominant->loop;
                frame.blend = 1;
            }
            if (expression && (!layerTimes || expression->size() != 1))
                frame.expression = std::make_shared<ExpressionPose>(expressionPoseFromJson(*expression));
            frame.expressionWeight = value.expressionWeight;
            frames_.push_back(std::move(frame));
        } catch (const std::exception& error) {
            reportFailure(animation.node+value.state,error);
        }
    }
    mixAudio(delta);
}

nlohmann::json PresentationRuntime::takeAnimationEvents(ecs::Entity entity) {
    if (revision_ != runtime_.sceneRevision()) return nlohmann::json::array();
    const auto found = animations_.find(entity);
    if (found == animations_.end()) return nlohmann::json::array();
    return found->second.machine.takeEvents();
}
std::string PresentationRuntime::uiDocument(){std::string result;runtime_.world().each<game::GameUiDocument>([&](auto,const auto& value){if(value.enabled&&result.empty())result=value.asset;});return result;}


nlohmann::json PresentationRuntime::footPlantObservation(const std::string& node) const {
    for (const auto& [entity, animation] : animations_)
        if (animation.post && animation.node == node) return animation.post->footPlantObservation();
    return {};
}

nlohmann::json PresentationRuntime::lookAtObservation(const std::string& node) const {
    for (const auto& [entity, animation] : animations_)
        if (animation.post && animation.node == node) return animation.post->lookAtObservation();
    return {};
}

nlohmann::json PresentationRuntime::springBoneObservation(const std::string& node) const {
    for (const auto& [entity, animation] : animations_)
        if (animation.post && animation.node == node) return animation.post->springBoneObservation();
    return {};
}

void PresentationRuntime::updateCharacterPose(const scene::SceneDescription& scene, const PhysicsWorld& physics,
                                               double delta, bool observe) {
    for (auto& [entity, animation] : animations_) {
        const auto& layers = animation.machine.clipLayers();
        const bool layered = !layers.empty() && !layers.front().layer->graphClips.empty();
        if (!animation.post && !layered) continue;
        const auto frame = std::find_if(frames_.begin(),frames_.end(),
            [&](const auto& value){return value.node == animation.node;});
        if (frame == frames_.end()) continue;
        bool bindingReady = false;
        const auto withdraw = [&] {
            if (!bindingReady && animation.post && animation.mesh && animation.post->boundTo(animation.mesh)) {
                try {
                    animation.post->advanceHiddenLayers(*frame, animation.machine.inertialization(), delta);
                } catch (const std::exception& error) {
                    reportFailure("history:" + animation.node + animation.asset, error);
                }
            }
            frames_.erase(frame);
        };
        try {
            const auto node = std::find_if(scene.nodes.begin(),scene.nodes.end(),
                [&](const auto& value){return value.id == animation.node;});
            if (node == scene.nodes.end()) {
                if (layered) withdraw();
                continue;
            }
            const auto resource = std::find_if(scene.resources.begin(),scene.resources.end(),
                [&](const auto& value){return value.id == node->resourceId;});
            if (resource == scene.resources.end()) throw std::invalid_argument("Pose stack requires a bound mesh");
            const auto& path = resource->path;
            if (animation.meshPath != path || !animation.mesh) {
                auto mesh = resolveAnimationMesh(level_,std::filesystem::u8path(path));
                if (layered) {
                    // Do not publish old node indices against the replacement rig.
                    auto candidate = animation.machine;
                    candidate.bindLayerModel(*mesh);
                    static_cast<void>(sampleAnimationBlend(*mesh, candidate.samples()));
                    frame->clipLayers = candidate.clipLayers();
                    animation.machine = std::move(candidate);
                }
                animation.mesh = std::move(mesh);
                animation.meshPath = path;
            }
            bindingReady = true;
            if (!animation.post) continue;
            if (!animation.post->boundTo(animation.mesh))
                animation.post->bind(path,animation.mesh,std::make_shared<const PreparedAssetAnimations>(*animation.mesh));
            const auto model = resolveSingleNodeWorldTransform(scene,static_cast<std::size_t>(node-scene.nodes.begin()));
            std::optional<internal::Vector3> target;
            if (const auto id = animation.post->targetNode(); !id.empty()) {
                const auto found = std::find_if(scene.nodes.begin(),scene.nodes.end(),
                    [&](const auto& value){return value.id == id;});
                if (found != scene.nodes.end()) {
                    const auto world = resolveSingleNodeWorldTransform(scene,static_cast<std::size_t>(found-scene.nodes.begin()));
                    target = internal::Vector3{world[12],world[13],world[14]};
                }
            }
            animation.post->evaluate(*frame,model,runtime_,physics,entity,delta,observe,target,
                                     animation.machine.inertialization());
        } catch (const std::exception& error) {
            // A rejected replacement can recover on the next valid model.
            if (layered) withdraw();
            else animation.post.reset();
            reportFailure("pose:"+animation.node+animation.asset,error);
        }
    }
}

} // namespace azurerender
