#include "render/scene_passes/SceneMotionPass.hpp"
#include "render/scene_passes/SceneRecordingTransform.hpp"
#include "render/scene_passes/SceneMeshStore.hpp"
#include "render/scene_passes/SceneMaterialTable.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "render/MaterialCutout.hpp"
#include "render/OutlineProjectionResources.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string_view>
namespace azurerender {
namespace {
class Operation {
    bool& active_;

  public:
    explicit Operation(bool& v) : active_(v) {
        if (v) throw std::logic_error("Motion preparation in progress");
        active_ = true;
    }
    Operation(const Operation&) = delete;
    ~Operation() { active_ = false; }
};
} // namespace
void SceneMotionPass::initialize(rhi::IRhi& backend, rhi::IGpuAllocator& allocator, const Setup& setup) {
    Operation hold(busy_);
    if (gpu_) throw std::logic_error("Motion output already attached");
    auto* target = setup.output ? setup.output : setup.reflection;
    if (setup.ellipse && target)
        throw std::invalid_argument(
            "coverageTexture ellipse-major requires a spatial configuration without motion output");
    if (setup.materials > UINT32_MAX)
        throw std::length_error("Motion material count exceeds descriptor addressing");
    if (!target) return;
    auto pending = std::make_unique<MotionVectorPass>(backend, allocator, *target, setup.shaders,
                                                      static_cast<unsigned>(setup.materials), setup.slots,
                                                      setup.culling, setup.depth);
    gpu_ = std::move(pending);
    target_ = target;
    reflectionOnly_ = target == setup.reflection;
}
MotionVectorPass& SceneMotionPass::encoder() const {
    if (!gpu_) throw std::logic_error("Motion output is detached");
    return *gpu_;
}
void SceneMotionPass::releaseTarget() noexcept {
    if (busy_) return;
    Operation hold(busy_);
    target_ = nullptr;
    gpu_.reset();
    reflectionOnly_ = false;
    draws_.clear();
    reflections_.clear();
    previousValid_ = 0;
}
void SceneMotionPass::clearHistory(const TemporalPreparedFrame*& published) noexcept {
    published = nullptr;
    temporal_.clear();
    history_.clear();
    scratch_.clear();
    draws_.clear();
    reflections_.clear();
    previousValid_ = 0;
    jitter_ = {};
}
SceneMotionPass::Sampling SceneMotionPass::prepareView(const View& input,
                                                       const TemporalPreparedFrame*& published) {
    Operation hold(busy_);
    TemporalFrameInfo frame;
    frame.width = std::max(input.width, 1U);
    frame.height = std::max(input.height, 1U);
    frame.sceneGeneration = input.generation;
    frame.cameraCut = input.cut;
    frame.projection = input.projection;
    frame.viewProjection = internal::multiply(input.projection, input.view);
    frame.exposureScale = std::exp2(input.exposure);
    const auto finite = [](const auto& matrix) {
        return std::all_of(matrix.begin(), matrix.end(), [](float value) { return std::isfinite(value); });
    };
    published = nullptr;
    if (input.width && input.height && finite(frame.projection) && finite(frame.viewProjection))
        published = &temporal_.prepare(frame);
    else
        temporal_.clear();
    jitter_ = {};
    auto projection = input.projection;
    if (enabled() && input.temporal && published && published->previous) {
        jitter_ = temporalJitterPixels(published->sampleIndex);
        const float x = 2 * jitter_[0] / frame.width, y = 2 * jitter_[1] / frame.height;
        for (unsigned column = 0; column < 4; ++column) {
            projection[column * 4] += x * input.projection[column * 4 + 3];
            projection[column * 4 + 1] += y * input.projection[column * 4 + 3];
        }
    }
    return {projection, jitter_};
}
bool SceneMotionPass::submit(std::uint64_t submission, const TemporalPreparedFrame*& published) noexcept {
    published = nullptr;
    const bool accepted = temporal_.commit(submission);
    if (accepted) history_.commit(submission);
    published = temporal_.committed() ? &*temporal_.committed() : nullptr;
    return accepted;
}
void SceneMotionPass::abandon(const TemporalPreparedFrame*& published) noexcept {
    published = nullptr;
    temporal_.cancel();
    history_.cancel();
    published = temporal_.committed() ? &*temporal_.committed() : nullptr;
}
void SceneMotionPass::prepare(const Geometry& geometry, const Bindings& bindings) {
    Operation hold(busy_);
    if (!enabled()) throw std::logic_error("Motion preparation requires an output");
    draws_.clear();
    reflections_.clear();
    previousValid_ = 0;
    try {
        stage(geometry, bindings);
    } catch (...) {
        history_.cancel();
        draws_.clear();
        reflections_.clear();
        scratch_.clear();
        previousValid_ = 0;
        throw;
    }
}
void SceneMotionPass::stage(const Geometry& geometry, const Bindings& bindings) {
    using internal::primitiveGizmoTransform;
    using internal::primitiveMirroredTransform;
    const auto& snapshot = geometry.snapshot;

    auto& poses = scratch_;
    bool aligned = poses.size() == snapshot.instances.size();
    for (std::size_t i = 0; aligned && i < poses.size(); ++i) {
        const auto& instance = snapshot.instances[i];
        const std::string_view node =
            instance.nodeId.empty() ? std::string_view{"$default"} : std::string_view{instance.nodeId};
        aligned = std::string_view{poses[i].identity.node} == node &&
                  poses[i].identity.geometry == instance.meshKey;
    }
    poses.resize(snapshot.instances.size());
    std::map<std::pair<std::string, std::uint32_t>, std::uint32_t> replicas;
    for (std::size_t i = 0; i < snapshot.instances.size(); ++i) {
        const auto& instance = snapshot.instances[i];
        const auto& mesh = geometry.mesh(instance.meshKey);
        const auto& pose = geometry.pose(instance.sourceIndex);
        auto& previous = poses[i];
        if (!aligned) {
            const std::string_view node =
                instance.nodeId.empty() ? std::string_view{"$default"} : std::string_view{instance.nodeId};
            previous.identity.node.assign(node.data(), node.size());
            previous.identity.geometry = instance.meshKey;
            previous.identity.replica = replicas[{previous.identity.node, instance.meshKey}]++;
        }
        previous.model = instance.model;
        const bool staticBind = aligned && &pose.pose == geometry.bindPoses.at(instance.meshKey).get() &&
                                previous.joints.size() == pose.pose.jointMatrices.size();
        if (!staticBind) previous.joints = pose.pose.jointMatrices;
        if (geometry.morph.at(instance.meshKey).weightCount > 0)
            previous.morphWeights = flattenMorphGpuWeights(mesh, pose.pose);
        else
            previous.morphWeights.clear();
        previous.legacyMorph = pose.morph;
        previous.vertexCount = static_cast<std::uint32_t>(mesh.vertices.size());
        previous.morphTableBase = geometry.morph.at(instance.meshKey).tableBase;
    }
    MotionPoseView view;
    view.cameraPosition = bindings.camera;
    view.outlinePixels = snapshot.settings.outline.silhouetteWidthPixels;
    if (snapshot.gizmo.active && snapshot.gizmo.selectedPrimitive >= 0) {
        view.selectedPrimitive = static_cast<unsigned>(snapshot.gizmo.selectedPrimitive);
        view.gizmo = primitiveGizmoTransform(snapshot.gizmo, view.selectedPrimitive);
    }
    history_.stageReusable(poses, view);
    const auto* temporal = temporal_.pending() ? &*temporal_.pending() : nullptr;
    const auto packed = history_.pack(temporal && temporal->previous ? temporal->previous->viewProjection
                                                                     : motionIdentityMatrix(),
                                      temporal ? temporal->previousSubmission : 0, 128ULL * 1024 * 1024);
    previousValid_ = packed.validObjects;
    MotionVectorInputs inputs;
    inputs.instances = &bindings.instances;
    inputs.joints = &bindings.joints;
    inputs.weights = &bindings.weights;
    inputs.targets = &bindings.targets;
    inputs.outline = bindings.outline ? &bindings.outline->buffer() : inputs.instances;
    const auto matCount = geometry.materials.size();
    if (!matCount) throw std::logic_error("Missing motion material bindings");
    inputs.colors.reserve(matCount);
    inputs.masks.reserve(matCount);
    const auto addMaterials = [&](const LoadedAsset& asset, std::size_t key) {
        const auto& range = geometry.materials.range(key);
        for (std::size_t i = 0; i < range.count; ++i) {
            const auto& binding = geometry.materials.at(range.first + i);
            inputs.colors.push_back(asset.materials.at(i).coverageTexture.present ? binding.metallicRoughness
                                                                                  : binding.baseColor);
            inputs.masks.push_back(binding.baseColor);
        }
    };
    for (std::size_t key = 0; key < geometry.bindPoses.size(); ++key)
        addMaterials(geometry.mesh(key), key);
    if (bindings.outline) inputs.masks = bindings.outline->masks();
    inputs.coverage = bindings.coverage;
    if (!inputs.coverage.view || !inputs.coverage.sampler) inputs.coverage = inputs.colors.front();
    gpu_->prepare(bindings.slot, packed, inputs);
    // Match the colour order: opaque geometry, visible shells, transparent
    // surfaces. Transparent pixels explicitly reject accumulated history.
    const bool reflectionOnly = reflectionOnly_;
    const unsigned stageCount = reflectionOnly ? 1U : 3U;
    for (unsigned stage = 0; stage < stageCount; ++stage)
        for (const auto source : snapshot.visibleIndices) {
            const auto& instance = snapshot.instances[source];
            const auto key = instance.meshKey;
            const auto& mesh = geometry.mesh(key);
            const auto materialBase = geometry.materials.range(key).first;
            for (std::size_t primitiveIndex = 0; primitiveIndex < mesh.primitives.size(); ++primitiveIndex) {
                const auto& primitive = mesh.primitives[primitiveIndex];
                const auto& m = mesh.materials.at(primitive.materialIndex);
                if (m.showcasePlatform > .5F && !snapshot.settings.characterPresentation.platformEnabled)
                    continue;
                const bool reactive =
                    m.alphaMode == AssetAlphaMode::Blend || m.materialClass == AssetMaterialClass::Overlay;
                const bool shell = stage == 1;
                if (shell) {
                    if (reactive || m.showcasePlatform > .5F ||
                        !((m.materialFeatures & MaterialFeatureSilhouetteOutline) != 0 ||
                          (!snapshot.settings.sceneLightingEnabled &&
                           snapshot.settings.silhouetteOutlineEnabled)))
                        continue;
                } else if (reactive != (stage == 2))
                    continue;
                forEachPrimitiveOpacityRun(
                    snapshot.nodeWorldOpacities, primitive.nodeIndex, source, 1,
                    [&](const PrimitiveOpacityRun& run) {
                        if (run.opacity == 0) return;
                        const auto& streams = geometry.meshes.at(key);
                        MotionVectorDraw draw;
                        draw.vertices = streams.vertices.buffer;
                        draw.indices = streams.indices.buffer;
                        if (primitive.firstIndex > UINT32_MAX || primitive.indexCount > UINT32_MAX)
                            throw std::length_error("Motion geometry exceeds indexed draw range");
                        draw.firstIndex = static_cast<std::uint32_t>(primitive.firstIndex);
                        draw.indexCount = static_cast<std::uint32_t>(primitive.indexCount);
                        draw.instance = source;
                        draw.mirrored =
                            primitiveMirroredTransform(instance.model, snapshot.gizmo, primitiveIndex);
                        draw.doubleSided = m.doubleSided;
                        draw.shell = shell;
                        auto& push = draw.push;
                        const auto cutout = MaterialCutout::of(m);
                        push.alphaCutoff = cutout.parameter;
                        push.material = static_cast<std::uint32_t>(materialBase + primitive.materialIndex);
                        push.primitive = static_cast<unsigned>(primitiveIndex);
                        push.gizmo = primitiveGizmoTransform(snapshot.gizmo, primitiveIndex);
                        push.flags = cutout.mode | (reactive ? 16U : 0U) |
                                     (bindings.outline ? 256U : 0U) | (shell ? 512U : 0U);
                        if (m.outlineSurface.present &&
                            (m.materialFeatures & MaterialFeatureSilhouetteOutline) != 0)
                            push.flags |= 1024U;
                        push.camera = {bindings.camera[0], bindings.camera[1], bindings.camera[2], 0};
                        const auto tile = shell && m.outlineSurface.maskInstanceInterior
                                              ? snapshot.buffers.outlineMaskTiles.at(source)
                                              : UINT32_MAX;
                        std::memcpy(&push.camera[3], &tile, 4);
                        push.detail = {m.featureParameters[0], 0, 0, 0};
                        const auto frameFeatures = bindings.materialFrame.features(m);
                        std::memcpy(&push.detail[1], &frameFeatures, 4);
                        if (temporal) {
                            push.detail[2] = 2 * jitter_[0] / temporal->current.width;
                            push.detail[3] = 2 * jitter_[1] / temporal->current.height;
                        }
                        push.outline = {view.outlinePixels, float(temporal ? temporal->current.width : 1),
                                        float(temporal ? temporal->current.height : 1), run.opacity};
                        if (!reflectionOnly) draws_.push_back(draw);
                        if (stage == 0) reflections_.push_back(draw);
                    });
            }
        }
}
} // namespace azurerender
