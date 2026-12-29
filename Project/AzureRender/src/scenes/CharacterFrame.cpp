#include "scenes/CharacterSceneRenderer.hpp"
#include "assets/AssetDeformation.hpp"
#include "assets/MaterialData.hpp"
#include "assets/MaterialFrame.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/RecordingWorkerPool.hpp"
#include "render/RenderMath.hpp"
#include "render/RenderSettings.hpp"
#include "render/StableDepthOrder.hpp"
#include "resources/BinaryFile.hpp"
#include "scene/MaterialEmission.hpp"
#include "scene/RenderComponentSet.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
using namespace internal;

// The main view has already written the camera block. Publish the optional
// fields only after this frame's instance bounds and joint poses are frozen.
// The time-independent copy is also the key for cached static draws.
void CharacterSceneRenderer::prepareLocalTransport(const SceneFrameData& frame) {
    const bool lit = view_.settings && view_.settings->sceneLightingEnabled;
    auto* camera = static_cast<char*>(bindings_.uniformBuffers.at(frame.currentFrame).mapped);
    if (lighting_.indirectLight) {
        lighting_.indirectLight->update(view_.scene, view_.transforms.resolve(view_.scene), frame.deltaSeconds, lit);
        const auto& rows = lighting_.indirectLight->rows();
        auto& buffer = lighting_.grids.at(frame.currentFrame);
        const auto bytes = rows.size() * sizeof(rows[0]);
        std::memcpy(static_cast<char*>(buffer.mapped) + lighting_.indirectLightOffset, rows.data(), bytes);
        device_.allocator->flush(buffer, lighting_.indirectLightOffset, bytes);
        auto& dimensions = view_.staticCamera.irradianceDimensionsEnabled;
        dimensions[3] += 16.F;
        std::memcpy(camera + offsetof(mesh::UniformBufferObject, irradianceDimensionsEnabled),
                    &dimensions, sizeof(dimensions));
    }
}

void CharacterSceneRenderer::updateFrame(const SceneFrameData& frame) {
    if (frame.sceneSnapshot != nullptr) {
        // GPU resources retain their load-time ordering; runtime nodes and
        // lights are refreshed before uniforms, culling and draw snapshots.
        const auto& srcNodes = frame.sceneSnapshot->nodes;
        const std::uint64_t srcGen = frame.sceneSnapshot->layoutGeneration;
        bool sameNodeLayout = view_.scene.nodes.size() == srcNodes.size();
        if (sameNodeLayout && !(srcGen != 0 && srcGen == view_.cachedSceneLayoutGeneration)) {
            for (std::size_t i = 0; sameNodeLayout && i < srcNodes.size(); ++i) {
                sameNodeLayout = view_.scene.nodes[i].id == srcNodes[i].id &&
                                 view_.scene.nodes[i].parentId == srcNodes[i].parentId &&
                                 view_.scene.nodes[i].resourceId == srcNodes[i].resourceId;
            }
        }
        if (sameNodeLayout) {
            for (std::size_t i = 0; i < srcNodes.size(); ++i) {
                view_.scene.nodes[i].translation = srcNodes[i].translation;
                view_.scene.nodes[i].rotation = srcNodes[i].rotation;
                view_.scene.nodes[i].scale = srcNodes[i].scale;
                view_.scene.nodes[i].visible = srcNodes[i].visible;
                view_.scene.nodes[i].objectShadow = srcNodes[i].objectShadow;
                if (view_.scene.nodes[i].renderComponents != srcNodes[i].renderComponents)
                    view_.scene.nodes[i].renderComponents = srcNodes[i].renderComponents;
            }
            view_.scene.layoutGeneration = srcGen;
            view_.cachedSceneLayoutGeneration = srcGen;
        } else {
            view_.scene.nodes = srcNodes;
            view_.scene.layoutGeneration = srcGen;
            view_.cachedSceneLayoutGeneration = srcGen;
            skin_.cachedNodeLayoutValid = false;
        }
        view_.scene.lights = frame.sceneSnapshot->lights;
        view_.scene.reflectionProbe = frame.sceneSnapshot->reflectionProbe;
        if (view_.scene.irradianceVolume.variants != frame.sceneSnapshot->irradianceVolume.variants)
            throw std::invalid_argument("Irradiance grid changes require reloading scene resources");
        view_.scene.irradianceVolume = frame.sceneSnapshot->irradianceVolume;
    }
    if (frame.renderSettings) view_.setSettings(*frame.renderSettings);
    if (bindings_.sampling.needsEllipse() && view_.settings &&
        (view_.settings->antiAliasing == 3 || view_.settings->antiAliasing == 4))
        throw std::invalid_argument("coverageTexture ellipse-major requires single-sample spatial rendering");
    view_.currentFrame = frame.currentFrame;
    if (surface_.surfaceRadiance) surface_.surfaceRadiance->beginStatisticsFrame(static_cast<unsigned>(view_.currentFrame));
    view_.cameraPosition = {frame.cameraPosition[0], frame.cameraPosition[1], frame.cameraPosition[2]};
    view_.cameraTarget = {frame.cameraTarget[0], frame.cameraTarget[1], frame.cameraTarget[2]};
    view_.rotationAngle = frame.rotationAngle;
    view_.selectedPrimitiveIndex = frame.selectedPrimitiveIndex;
    view_.gizmoTranslation = {frame.gizmoTranslation[0], frame.gizmoTranslation[1], frame.gizmoTranslation[2]};
    view_.gizmoRotation = {frame.gizmoRotation[0], frame.gizmoRotation[1], frame.gizmoRotation[2]};
    view_.gizmoScale = {frame.gizmoScale[0], frame.gizmoScale[1], frame.gizmoScale[2]};
    view_.gizmoActive = frame.gizmoActive;
    view_.qaIsolationMode = frame.qaIsolationMode;
    view_.qaEffectMode = frame.qaEffectMode;
    view_.qaEffectEnabled = frame.qaEffectEnabled;
    view_.qaHarnessEnabled = frame.qaHarnessEnabled;
    updateUniformBuffer(frame);
    skinningFeature_.buildInstances();
    if (view_.features.shadows) shadowFeature_.bindInstances();
    skinningFeature_.prepare(frame);
    if (view_.features.shadows) shadowFeature_.prepare(frame);
    if (!view_.features.depthOnly) surfaces_.prepare(frame);
    const auto occlusion = skin_.occlusion.output(view_.currentFrame);
    buildSceneState();
    view_.playback = frame.playback;
    if (view_.features.outline) outlineFeature_.prepare(frame);
    publishInstanceSnapshot(occlusion, static_cast<float>(frame.timeSeconds));
    if (view_.features.depthOnly) {
        depthOnly_.prepare(frame);
        return;
    }
    if (lighting_.indirectLight) prepareLocalTransport(frame);
    if (view_.features.reflections) reflectionFeature_.prepare(frame);
    skinningFeature_.prepareMotion();
}

RecordingBufferSet CharacterSceneRenderer::prepareRecordingBuffers(SceneOcclusionPass::Output occlusion) {
    RecordingBufferSet buffers;
    if (occlusion.buffer) {
        buffers.conservativeIndirect = occlusion.buffer->buffer;
        if (const auto* selected = surface_.radianceSelection.indirect(view_.currentFrame)) {
            buffers.radianceSelectionIndirect = selected->buffer;
            buffers.radianceFastOffset = selected->fastOffset;
        }
        buffers.conservative = skin_.occlusion.takeMapping(view_.currentFrame);
    }
    buffers.vertices.reserve(inventory_.meshResourceCount());
    buffers.indices.reserve(inventory_.meshResourceCount());
    buffers.vertexColors.reserve(inventory_.meshResourceCount());
    buffers.multiDrawIndirect = device_.multiDrawIndirect;
    buffers.maxDrawIndirectCount = device_.maxDrawIndirectCount;
    // A depth camera has one deliberately empty transparency list per mesh.
    const auto mappingCount = view_.features.depthOnly ? inventory_.meshResourceCount()
                                                       : surface_.transparentPrimitivesByMesh.size();
    buffers.transparentPrimitives.resize(mappingCount);
    for (std::size_t key = 0; key < surface_.transparentPrimitivesByMesh.size(); ++key) {
        const auto& mesh = inventory_.meshes.at(key);
        for (const auto* primitive : surface_.transparentPrimitivesByMesh[key])
            buffers.transparentPrimitives[key].push_back(
                static_cast<std::size_t>(primitive - mesh.primitives.data()));
    }
    for (std::uint32_t key = 0; key < inventory_.meshResourceCount(); ++key) {
        const auto& streams = inventory_.gpu->at(key);
        buffers.vertices.push_back(streams.vertices.buffer);
        buffers.indices.push_back(streams.indices.buffer);
        buffers.vertexColors.push_back(inventory_.gpu->colors(key));
    }
    if (surface_.gpuTransparentTickets[view_.currentFrame])
        buffers.transparentIndices = surface_.gpuTransparentSort->indices(static_cast<unsigned>(view_.currentFrame)).buffer;
    else if (!surface_.oitIndexBuffers.empty())
        buffers.transparentIndices = surface_.oitIndexBuffers[view_.currentFrame].buffer;
    return buffers;
}

void CharacterSceneRenderer::publishInstanceSnapshot(SceneOcclusionPass::Output occlusion, float timeSeconds) {
    SceneInstanceSnapshot snapshot;
    snapshot.settings = *view_.settings;
    auto& policy = snapshot.draw;
    policy.material = view_.materialFrame(skin_.motion.enabled());
    policy.timeSeconds = timeSeconds;
    policy.samples = view_.rasterizationSamples;
    policy.width = view_.renderWidth;
    policy.screenReflection = reflection_.active[view_.currentFrame];
    policy.primitiveIds = surface_.surfaceRadiance || shadows_.history;
    if (SceneReferenceDepthPass::active(surface_.referenceCamera).visibility)
        policy.referenceNormalAxes = referencePositionFrameCode(surface_.referenceCamera->descriptor().frame);
    policy.opaqueRadiance = surface_.opaqueRadianceActive;
    policy.isolation = view_.qaIsolationMode;
    policy.effect = view_.qaEffectMode;
    policy.effectEnabled = view_.qaEffectEnabled;
    if (snapshot.settings.nprLighting.enabled) {
        using Mode = LightShape::CharacterResponse::SpecialMode;
        for (const auto& light : lighting_.frameLights.lights()) {
            const auto& response = light.shape.characterResponse;
            if (!response.present || !light.shape.receivers.characters || light.intensity <= 0.F) continue;
            policy.screenRim |= response.specialMode == Mode::ScreenRim;
            policy.materialRim |= response.specialMode == Mode::MaterialRim;
        }
    }
    snapshot.frameIndex = static_cast<std::uint32_t>(view_.currentFrame);
    snapshot.gizmo = {view_.selectedPrimitiveIndex, view_.gizmoActive, view_.gizmoTranslation, view_.gizmoRotation, view_.gizmoScale};
    snapshot.singlePassOpaqueActive = surface_.singlePassOpaqueActive;
    snapshot.materialOrigins = surface_.materialOriginInstances;
    if ((!surface_.singlePassOpaqueActive || skin_.visibilityPrototype) && skin_.gpuCullingFrames[view_.currentFrame])
        snapshot.indirectBuffer = skin_.gpuCullingFrames[view_.currentFrame]->output().buffer;

    snapshot.visibleIndices.reserve(skin_.visibleInstances.size());
    for (const auto* instance : skin_.visibleInstances)
        snapshot.visibleIndices.push_back(instance->sourceIndex);
    snapshot.buffers = prepareRecordingBuffers(occlusion);

    snapshot.shadowViewSpans.resize(shadows_.activeShadowCascades);
    for (std::size_t c = 0; c < shadows_.activeShadowCascades; ++c) {
        scene::InstanceSpanBuilder spans(snapshot.shadowViewSpans[c],
                                         scene::InstanceSpanBuilder::Facing::TwoSided);
        const std::uint8_t bit = static_cast<std::uint8_t>(1U << c);
        for (std::size_t slot = 0; slot < skin_.sceneInstances.size(); ++slot) {
            if (!skin_.cullingEnabled || (shadows_.instanceShadowCascadeMasks[slot] & bit)) spans.append(skin_.sceneInstances[slot]);
        }
    }
    snapshot.nodeWorldOpacities = std::move(skin_.nodeOpacities);
    // Resolve stable slot names after visibility and material binding. A hidden
    // target contributes no instances until its renderer becomes visible.
    for (const auto& node : view_.scene.nodes) {
        const auto* control = node.renderComponents ? node.renderComponents->get<scene::MaterialEmission>() : nullptr;
        if (!control || control->slot.empty()) continue;
        const auto& target = control->targetNode.empty() ? node.id : control->targetNode;
        for (const auto& instance : skin_.sceneInstances) {
            if (instance.nodeId != target) continue;
            const auto& mesh = inventory_.meshes.at(instance.meshKey);
            const auto& materials = mesh.materials;
            auto slot = std::find_if(materials.begin(), materials.end(),
                                     [&](const auto& m) { return m.slotId == control->slot; });
            auto index = static_cast<std::uint32_t>(slot - materials.begin());
            if (slot == materials.end()) {
                const auto ids = materialSlotIds(mesh);
                const auto named = std::find(ids.begin(), ids.end(), control->slot);
                if (named == ids.end())
                    throw std::invalid_argument("Unknown material emission slot on " + target + ": " + control->slot);
                index = static_cast<std::uint32_t>(named - ids.begin());
            }
            snapshot.emissionGains.bind(instance.sourceIndex, index, control->gain);
        }
    }
    if (view_.features.outline) outlineFeature_.publishMask(snapshot.buffers);
    snapshot.instances = std::move(skin_.sceneInstances);
    snapshot.visibleSpans = std::move(skin_.visibleSpansByMeshKey);
    snapshot.indirectOffsets = std::move(skin_.indirectInstanceOffsets);
    if (view_.features.depthOnly) snapshot.transparentOffsets.resize(snapshot.instances.size());
    else snapshot.transparentOffsets = std::move(surface_.transparentIndexOffsets);
    snapshot.objectShadowPages = std::move(shadows_.objectShadowPages);
    skin_.snapshot = std::move(snapshot).freeze();
    skin_.visibleInstances.clear();
}

void CharacterSceneRenderer::invalidateTemporalHistory() noexcept {
    surface_.staticDraws.invalidate();
    skin_.motion.clearHistory(view_.state.temporalFrame);
    surface_.referencePass.abandon();
    if (view_.features.reflections) reflectionFeature_.onFrameAbandoned();
    view_.samplingJitter = {};
}

void CharacterSceneRenderer::onFrameSubmitted(std::uint64_t submission) noexcept {
    if (!view_.features.depthOnly) surfaces_.onFrameSubmitted(submission);
    skinningFeature_.onFrameSubmitted(submission);
    if (view_.features.shadows) shadowFeature_.onFrameSubmitted(submission);
    const bool advanced = skin_.motion.submit(submission, view_.state.temporalFrame);
    if (view_.features.reflections) {
        if (advanced) reflectionFeature_.onFrameSubmitted(submission);
        else reflectionFeature_.onFrameAbandoned();
    }
}

void CharacterSceneRenderer::onFrameAbandoned() noexcept {
    if (!view_.features.depthOnly) surfaces_.onFrameAbandoned();
    skinningFeature_.onFrameAbandoned();
    if (view_.features.shadows) shadowFeature_.onFrameAbandoned();
    skin_.motion.abandon(view_.state.temporalFrame);
    if (view_.features.reflections) reflectionFeature_.onFrameAbandoned();
}

void CharacterSceneRenderer::buildSceneState() {
    view_.state.pickables.resize(skin_.sceneInstances.size());
    for (std::size_t i = 0; i < skin_.sceneInstances.size(); ++i) {
        const auto& instance = skin_.sceneInstances[i];
        const auto* mesh = &inventory_.meshes.at(instance.meshKey);
        const auto* pose =
            instance.sourceIndex < skin_.instancePoses.size() ? &skin_.instancePoses[instance.sourceIndex] : nullptr;
        auto& dst = view_.state.pickables[i];
        if (dst.node != instance.nodeId) dst.node = instance.nodeId;
        dst.asset = mesh;
        dst.model = instance.model;
        dst.pose = pose ? pose->pose.get() : nullptr;
        dst.morph = pose ? pose->morph : std::array<float, 2>{};
    }
    view_.state.asset = &inventory_.meshes.front();
    view_.state.modelMatrix = view_.currentModel.data();
    view_.state.selectedPrimitiveIndex = view_.selectedPrimitiveIndex;
    view_.state.primitiveCount = inventory_.meshes.front().primitives.size();
}

} // namespace azurerender
