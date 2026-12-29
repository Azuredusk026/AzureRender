#include "animation/PosePostProcessStack.hpp"
#include "animation/LookAt.hpp"
#include "animation/LayerPathCache.hpp"
#include "animation/PoseInertializer.hpp"
#include "runtime/RuntimeFootPlant.hpp"
#include "runtime/RuntimeSpringBones.hpp"
#include "scene/SurfaceContacts.hpp"

namespace azurerender {

PosePostProcessStack::PosePostProcessStack(const nlohmann::json& graph, std::optional<std::uint32_t> idleClip)
    : idle_(idleClip) {
    if (graph.contains("reuseSampledPose")) {
        const auto& flag = graph.at("reuseSampledPose");
        if (!flag.is_boolean()) throw std::invalid_argument("reuseSampledPose must be boolean");
        reuseSampledPose_ = flag.get<bool>();
    }
    if (graph.contains("inertialization")) {
        if (graph.contains("graphLayers")) layerHistory_ = std::make_unique<GraphLayerHistory>();
        else history_ = std::make_unique<PoseInertializer>();
    }
    if (graph.contains("footPlant")) {
        if (!idle_ && graph.at("schemaVersion") != 6 && graph.at("schemaVersion") != 7)
            throw std::invalid_argument("footPlant requires a locomotion graph");
        feet_ = readFootPlant(graph.at("footPlant"));
    }
    if (graph.contains("lookAt")) lookAt_ = std::make_unique<LookAt>(graph.at("lookAt"));
    if (graph.contains("springBones")) springs_ = std::make_unique<RuntimeSpringBones>(graph.at("springBones"));
}

PosePostProcessStack::~PosePostProcessStack() = default;

bool PosePostProcessStack::active() const { return feet_ || lookAt_ || springs_ || history_ || layerHistory_; }

std::string PosePostProcessStack::targetNode() const {
    return lookAt_ ? lookAt_->targetNode() : std::string{};
}

void PosePostProcessStack::bind(const std::string& path, std::shared_ptr<const LoadedAsset> mesh,
                                std::shared_ptr<const PreparedAssetAnimations> animations) {
    if (!mesh || !animations) throw std::invalid_argument("Pose stack requires prepared animations and a mesh");
    if (mesh == mesh_) return;
    if (history_) history_->reset();
    if (layerHistory_) *layerHistory_ = {};
    if (feet_) feet_->bind(mesh);
    if (lookAt_) lookAt_->bind(*mesh);
    if (springs_) springs_->bind(path,mesh,animations);
    layerPaths_.reset();
    mesh_ = std::move(mesh);
    samples_ = std::move(animations);
}

void PosePostProcessStack::advanceHiddenLayers(const NodeAnimationFrame& frame,
                                                InertializationRequest inertia, double delta) {
    // A rejected mesh must not pause the interrupted blend on the last valid
    // skeleton. Do not run contacts, springs or rendering on the withdrawn frame.
    if (layerHistory_ && mesh_)
        static_cast<void>(layerHistory_->sample(*mesh_, frame, samples_.get(), inertia, delta));
}

void PosePostProcessStack::evaluate(NodeAnimationFrame& frame, const internal::Matrix4& model,
                                    const RuntimeLifecycle& runtime, const PhysicsWorld& physics,
                                    ecs::Entity entity, double delta, bool observe,
                                    const std::optional<internal::Vector3>& targetWorld,
                                    InertializationRequest inertia) {
    if (!active()) return;
    if (!mesh_) throw std::logic_error("Pose stack must be bound before evaluation");
    if (!(delta >= 0 && std::isfinite(delta))) throw std::invalid_argument("Invalid post-process time step");
    std::shared_ptr<scene::SurfaceContacts> contacts;
    if (feet_) {
        if (const auto* motion = runtime.world().tryGet<scene::SurfaceMotion>(entity)) {
            contacts = std::make_shared<scene::SurfaceContacts>();
            contacts->motion = *motion;
            if (const auto movement = physics.movement(entity)) {
                const auto& v = movement->last.velocity;
                contacts->speed = std::hypot(v[0], v[2]);
                contacts->grounded = movement->last.grounded;
                contacts->landings = movement->landings;
                contacts->impactSpeed = movement->impactSpeed;
            }
        }
        frame.surfaceContacts = contacts;
        feet_->observation = {};
        if (frame.samples.empty()) feet_->reset();
    }
    if (frame.samples.empty() && !lookAt_ && !springs_ && !history_ && !layerHistory_) {
        if (reuseSampledPose_) frame.inertialPose.reset();
        return;
    }

    frame.inertialPose.reset();
    if (reuseSampledPose_ && !layerPaths_ && !frame.clipLayers.empty())
        layerPaths_=std::make_unique<LayerPathCache>();
    auto pose = layerHistory_ ? layerHistory_->sample(*mesh_, frame, samples_.get(), inertia, delta)
                              : samplePresentedAnimationPose(*mesh_,frame,samples_.get(),layerPaths_.get());
    if (history_ || layerHistory_) {
        if (history_) history_->apply(*mesh_,pose,inertia,delta);
        if (!feet_ && !lookAt_ && !springs_) {
            frame.inertialPose = std::make_shared<const AssetPose>(std::move(pose));
            return;
        }
    }
    // A post-process stack and its renderer consume the same sampled clip
    // layers. Keep the unmodified sample local to this frame so that later
    // expressions, foot contacts and springs are each applied exactly once.
    if (history_ || layerHistory_ || reuseSampledPose_)
        frame.inertialPose = std::make_shared<const AssetPose>(pose);
    if (frame.expression) pose = applyExpressionPose(*mesh_,pose,*frame.expression,frame.expressionWeight);
    auto layer = std::make_shared<RuntimeBoneLayer>();
    layer->authored = frame.expression;
    layer->authoredWeight = frame.expressionWeight;
    if (feet_ && !frame.samples.empty()) {
        FootPlantFrame contact{*feet_,runtime,physics,entity,frame,model,pose,delta};
        contact.evaluate(*layer,observe,idle_.value_or(frame.clip),contacts.get());
    }
    if (lookAt_) lookAt_->evaluate(*mesh_,pose,*layer,model,targetWorld,observe);
    if (springs_) springs_->evaluate(pose,*layer,model,delta,observe);
    if (layer->bones.empty()) return;
    auto overlay = std::make_shared<ExpressionPose>();
    overlay->runtimeBones = std::move(layer);
    frame.expression = std::move(overlay);
    frame.expressionWeight = 1;
}

nlohmann::json PosePostProcessStack::footPlantObservation() const {
    return feet_ ? feet_->observation : nlohmann::json{};
}
nlohmann::json PosePostProcessStack::lookAtObservation() const {
    return lookAt_ ? lookAt_->observation() : nlohmann::json{};
}
nlohmann::json PosePostProcessStack::springBoneObservation() const {
    return springs_ ? springs_->observation() : nlohmann::json{};
}

} // namespace azurerender
