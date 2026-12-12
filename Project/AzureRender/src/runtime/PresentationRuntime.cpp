#include "runtime/PresentationRuntime.hpp"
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
const PresentationRuntime::CachedPresentationMesh& PresentationRuntime::loadCachedPresentationMesh(const std::string& path) {
    const auto fsPath = std::filesystem::u8path(path).lexically_normal();
    const std::string key = fsPath.generic_u8string();
    std::error_code ec;
    const auto size = std::filesystem::file_size(fsPath, ec);
    const auto mtime = ec ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(fsPath, ec);
    const std::uint64_t fileSize = ec ? 0 : static_cast<std::uint64_t>(size);
    const std::int64_t mtimeTicks = ec ? 0 : static_cast<std::int64_t>(mtime.time_since_epoch().count());
    const auto found = meshCache_.find(key);
    if (found != meshCache_.end() && found->second.mesh && found->second.animations
        && found->second.fileSize == fileSize && found->second.mtimeTicks == mtimeTicks && !ec) {
        return found->second;
    }
    if (meshCache_.size() >= 8) meshCache_.clear();
    auto mesh = std::make_shared<const LoadedAsset>(loadGltfAsset(path));
    auto prepared = std::make_shared<const PreparedAssetAnimations>(*mesh);
    auto& entry = meshCache_[key];
    entry.fileSize = fileSize;
    entry.mtimeTicks = mtimeTicks;
    entry.mesh = std::move(mesh);
    entry.animations = std::move(prepared);
    return entry;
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
    runtime_.world().each<game::Animator>([&](auto entity, auto& value) {
        const auto key = "anim:" + runtime_.nodeId(entity) + value.asset;
        if (!value.enabled || value.asset.empty() || animations_.count(entity) || failed_.count(key)) return;
        try {
            std::ifstream file(assets_.resolveReference(value.asset));
            const auto graph = nlohmann::json::parse(file);
            auto machine = AnimationStateMachine::parse(graph);
            machine.select(value.state);
            if (!machine.clipLayers().empty()) {
                const auto scene = runtime_.snapshotScene();
                const auto id = runtime_.nodeId(entity);
                const auto node = std::find_if(scene.nodes.begin(), scene.nodes.end(),
                    [&](const auto& candidate) { return candidate.id == id; });
                if (node == scene.nodes.end()) throw std::invalid_argument("Clip layers require a scene node");
                const auto model = std::find_if(scene.resources.begin(), scene.resources.end(),
                    [&](const auto& resource) { return resource.id == node->resourceId; });
                if (model == scene.resources.end()) throw std::invalid_argument("Clip layers require a bound model");
                const auto& cached = loadCachedPresentationMesh(model->path.u8string());
                if (machine.usesGraph()) machine.bindSkeleton(animationSkeletonPaths(*cached.mesh));
                validateMaskedAnimationLayers(*cached.mesh, machine.clipLayers());
            }
            if (machine.usesGraph()) bindMovementParameters(machine,runtime_.world(),entity);
            if (machine.advance(value.startTime)) value.state = machine.state();
            if (value.startTime > 0) machine.takeEvents();
            LocomotionBlendState locomotion;
            std::optional<std::uint32_t> idle;
            if (machine.locomotionProfile()) {
                evaluateLocomotion(*machine.locomotionProfile(),0,value.startTime,locomotion);
                idle = machine.locomotionProfile()->samples.front().clip;
            }
            auto post = std::make_unique<PosePostProcessStack>(graph,idle);
            if (!post->active()) post.reset();
            animations_.emplace(entity,Animation{value.asset,value.state,runtime_.nodeId(entity),
                std::move(machine),std::move(locomotion),std::move(post)});
        } catch (const std::exception& error) {
            reportFailure(key,error);
        }
    });
    synchronizeAudio();
}

void PresentationRuntime::setAnimationParameters(ecs::Entity entity, const nlohmann::json& parameters,
                                                  const std::string& expectedType) {
    const auto* animator = runtime_.world().tryGet<game::Animator>(entity);
    auto it = animations_.find(entity);
    if (revision_ != runtime_.sceneRevision() || it == animations_.end() || !animator ||
        !animator->enabled || it->second.asset != animator->asset || it->second.node != runtime_.nodeId(entity)) {
        synchronize();
        it = animations_.find(entity);
    }
    if (it == animations_.end() || !it->second.machine.usesGraph())
        throw std::invalid_argument("Animation parameters require an enabled v6 animator");
    if (!expectedType.empty()) {
        for (const auto& [name, value] : parameters.items())
            if (!it->second.machine.parameterMatches(name,expectedType))
                throw std::invalid_argument("Animation parameter declaration mismatch: " + name);
    }
    it->second.machine.setParameters(parameters);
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
            if (machine.usesGraph()) bindMovementParameters(machine,runtime_.world(),entity);
            if (machine.advance(delta,value.playbackRate)) value.state = animation.state = machine.state();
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
            if (machine.usesGraph()) {
                frame.samples = machine.samples();
            } else if (value.locomotion && machine.locomotionProfile()) {
                frame.samples = evaluateLocomotion(*machine.locomotionProfile(),value.locomotionSpeed,
                    delta,animation.locomotion).samples;
            } else animation.locomotion = {};
            if (!frame.samples.empty()) {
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
        if (!animation.post) continue;
        try {
            const auto frame = std::find_if(frames_.begin(),frames_.end(),
                [&](const auto& value){return value.node == animation.node;});
            const auto node = std::find_if(scene.nodes.begin(),scene.nodes.end(),
                [&](const auto& value){return value.id == animation.node;});
            if (frame == frames_.end() || node == scene.nodes.end()) continue;
            const auto resource = std::find_if(scene.resources.begin(),scene.resources.end(),
                [&](const auto& value){return value.id == node->resourceId;});
            if (resource == scene.resources.end()) throw std::invalid_argument("Pose stack requires a bound mesh");
            const auto& path = resource->path;
            const auto& cached = loadCachedPresentationMesh(path);
            animation.post->bind(path,cached.mesh,cached.animations);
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
            animation.post.reset();
            reportFailure("pose:"+animation.node+animation.asset,error);
        }
    }
}

} // namespace azurerender
