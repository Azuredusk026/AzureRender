#include "runtime/camera/GameCameraService.hpp"
#include "ecs/CameraComponents.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "ecs/ReferenceCameraComponents.hpp"
#include "render/CameraProjection.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "scene/SceneDescription.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <utility>

namespace azurerender {
namespace {
// Resolve only camera ancestry. A reachable cycle uses the complete scene's
// traversal order, which defines the existing deterministic cycle fallback.
class CameraWorldMatrices {
public:
    explicit CameraWorldMatrices(const scene::SceneDescription& scene)
        : scene_(scene), matrices_(scene.nodes.size()), state_(scene.nodes.size(),0) {
        indices_.reserve(scene.nodes.size());
        for(std::size_t index=0;index<scene.nodes.size();++index)
            if(!scene.nodes[index].id.empty())indices_.emplace(scene.nodes[index].id,index);
    }
    internal::Matrix4 resolve(std::size_t index) {
        if(state_[index]==2)return matrices_[index];
        const auto& node=scene_.nodes[index];
        const auto local=scene::composeTrs(node.translation,node.rotation,node.scale);
        if(state_[index]==1){cyclic_=true;state_[index]=2;return matrices_[index]=local;}
        state_[index]=1;
        auto world=local;
        const auto parent=indices_.find(node.parentId);
        if(!node.parentId.empty()&&parent!=indices_.end()&&parent->second!=index)
            world=internal::multiply(resolve(parent->second),local);
        state_[index]=2;
        return matrices_[index]=world;
    }
    bool cyclic() const noexcept{return cyclic_;}
    const internal::Matrix4& at(std::size_t index) const{return matrices_[index];}
private:
    const scene::SceneDescription& scene_;
    std::unordered_map<std::string,std::size_t> indices_;
    std::vector<internal::Matrix4> matrices_;
    std::vector<std::uint8_t> state_;
    bool cyclic_=false;
};
}

CameraViewDescriptor gameCameraView(const game::GameCamera& camera, const std::array<float,16>& matrix) {
    CameraViewDescriptor view;
    view.position = {matrix[12], matrix[13], matrix[14]};
    const auto forward = internal::normalize({-matrix[8], -matrix[9], -matrix[10]});
    view.target = internal::addVectors(view.position, forward);
    view.up = internal::normalize({matrix[4], matrix[5], matrix[6]});
    view.projection = camera.orthographic ? CameraProjectionKind::Orthographic : CameraProjectionKind::Perspective;
    view.fov = camera.fieldOfView * .017453292519943295F;
    view.orthoHeight = camera.orthographicHeight;
    view.nearPlane = camera.nearPlane;
    view.farPlane = camera.farPlane;
    view.projectionOffsetX = camera.projectionOffsetX;
    view.projectionOffsetY = camera.projectionOffsetY;
    validateCameraView(view, 1.F);
    return view;
}

CameraRenderType cameraOutputType(std::string_view type, std::string_view target, std::string_view base) {
    // A field editor can prepare the name before switching output modes.
    if (type == "target-texture" && target.empty())
        throw std::invalid_argument("A target-texture camera requires a named target");
    if (type != "overlay" && !base.empty())
        throw std::invalid_argument("Only an overlay can name a base camera");
    if (type == "base") return CameraRenderType::Base;
    if (type == "overlay") return CameraRenderType::Overlay;
    if (type == "target-texture") return CameraRenderType::TargetTexture;
    throw std::invalid_argument("Unknown camera output: " + std::string(type));
}

namespace {
void route(CameraRenderRequest& request, const game::CameraOutput& output,
           const CameraTargetBindings* bindings) {
    request.renderType = cameraOutputType(output.renderType, output.target, output.baseCamera);
    request.rendererId = output.rendererId;
    request.baseCamera = output.baseCamera;
    request.volumeMask = output.volumeMask;
    if (!output.inputCamera.empty()) request.dependsOn.push_back(output.inputCamera);
    if (request.renderType == CameraRenderType::TargetTexture) {
        if (!bindings || !bindings->count(output.target))
            throw std::invalid_argument("Unbound camera target: " + output.target);
        request.targetHandle = bindings->at(output.target);
    }
}

ReferenceCameraView calibrate(CameraViewDescriptor& view, const game::ReferenceCamera& reference,
                              const ReferenceCameraViews* views) {
    if (!views || !views->count(reference.view))
        throw std::invalid_argument("Reference camera view is not installed: " + reference.view);
    const auto& source = views->at(reference.view);
    const ReferenceCameraPose anchor{reference.anchorPosition, reference.anchorRight,
                                     reference.anchorUp, reference.anchorBack};
    auto relocated = relocateReferenceCamera(source, anchor, referenceCameraPose(view.position, view.target, view.up));
    view.referenceCalibration = ReferenceCameraCalibration{source, anchor, 1};
    return relocated;
}
} // namespace

void GameCameraSource::enumerate(const Submit& submit, GameCameraSelection* lens) const {
    const auto& world = runtime_.world();
    const auto* cameras = world.findComponentArray<game::GameCamera>();
    if (!cameras || !cameras->size()) return;
    std::unordered_map<std::string, const game::GameCamera*> byNode;
    byNode.reserve(cameras->size());
    for (std::size_t i = 0; i < cameras->size(); ++i) {
        const auto& camera = cameras->dense()[i];
        if (!camera.enabled) continue;
        auto id = runtime_.nodeId(cameras->entities()[i]);
        if (!id.empty()) byNode.emplace(std::move(id), &camera);
    }
    if (byNode.empty()) return;
    std::vector<std::pair<std::size_t, const game::GameCamera*>> candidates;
    for (std::size_t index = 0; index < scene_.nodes.size(); ++index) {
        const auto found = byNode.find(scene_.nodes[index].id);
        if (found != byNode.end()) candidates.emplace_back(index, found->second);
    }
    if (candidates.empty()) return;
    CameraWorldMatrices prepared(scene_);
    for (const auto& candidate : candidates) static_cast<void>(prepared.resolve(candidate.first));
    const auto fallback = prepared.cyclic() ? scene::resolveNodeWorldTransforms(scene_) : std::vector<internal::Matrix4>{};

    // The single-lens adapter keeps the existing sparse traversal and its
    // diagnostics. Full stack collection validates all participating cameras.
    CameraRenderRequest best;
    for (const auto& [index, camera] : candidates) {
        const auto& node = scene_.nodes[index];
        const auto entity = runtime_.entity(node.id);
        const auto* output = world.tryGet<game::CameraOutput>(entity);
        if (lens && output && (output->renderType == "overlay" || output->renderType == "target-texture"))
            continue;
        CameraRenderRequest request;
        request.cameraId = node.id;
        request.priority = camera->priority;
        if (lens && !best.cameraId.empty() && !CameraRegistry::prefersBase(request, best)) continue;
        const auto* ref = world.tryGet<game::ReferenceCamera>(entity);
        std::optional<ReferenceCameraView> reference;
        try {
            if (output) route(request, *output, targets_);
            request.camera.view = gameCameraView(*camera, fallback.empty() ? prepared.at(index) : fallback[index]);
            if (ref && ref->enabled) reference = calibrate(request.camera.view, *ref, references_);
        } catch (const std::exception& error) {
            const auto message = node.id + ": " + error.what();
            if (!lens) throw std::invalid_argument(message);
            lens->diagnostic = message;
            if (ref && ref->enabled) lens->referenceRejected = true;
            continue;
        }
        if (lens) {
            best.cameraId = node.id;
            best.priority = camera->priority;
            lens->referenceView = std::move(reference);
            lens->referenceName = lens->referenceView ? ref->view : std::string{};
        }
        submit(std::move(request));
    }
}

void GameCameraSource::collect(const Submit& submit) const { enumerate(submit, nullptr); }

GameCameraSelection GameCameraSource::primary() const {
    GameCameraSelection result;
    CameraRegistry registry;
    enumerate([&](CameraRenderRequest request) { registry.submit(std::move(request)); }, &result);
    if (const auto* primary = registry.primary()) {
        result.view = primary->camera.view;
        result.node = primary->cameraId;
    } else if (result.diagnostic.empty()) {
        result.diagnostic = "No enabled GameCamera";
    }
    return result;
}

GameCameraSelection resolveGameCamera(RuntimeLifecycle& runtime, const SceneDocument& scene) {
    return resolveGameCamera(runtime, scene.renderDescription());
}
GameCameraSelection resolveGameCamera(RuntimeLifecycle& runtime, const scene::SceneDescription& scene) {
    return GameCameraSource(runtime, scene).primary();
}
GameCameraSelection resolveGameCamera(RuntimeLifecycle& runtime, const scene::SceneDescription& scene,
                                      const ReferenceCameraViews& views) {
    return GameCameraSource(runtime, scene, &views).primary();
}

RenderSettings resolveCameraSettings(const CameraRenderRequest& request, const RenderSettings& base,
                                     const ecs::World& world, const ComponentRegistry& registry,
                                     double seconds, float defaultScatter) {
    auto settings = base;
    const auto& view = request.camera.view;
    validateCameraView(view, 1.F);
    settings.cameraView = view;
    settings.cameraNear = view.nearPlane;
    settings.cameraFar = view.farPlane;
    // Use the host's minimum coverage for a lens that starts beyond the
    // inherited shadows. Very narrow intervals may round back to the near plane.
    const float margin = (view.farPlane - view.nearPlane) * .001F;
    const float minimum = std::max(std::nextafter(view.nearPlane, view.farPlane),
                                   view.nearPlane + margin);
    settings.shadowDistance = std::clamp(settings.shadowDistance, minimum, view.farPlane);
    ecs::applyActivePostProcessVolume(world, settings, seconds, defaultScatter, view.position,
                                     registry.volumeRules(), request.volumeMask);
    return settings;
}
} // namespace azurerender
