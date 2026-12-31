#include "scenes/mesh/MeshFrameBuilder.hpp"
#include "render/ReferenceRasterProjection.hpp"
#include "render/SceneInstanceGpuData.hpp"
#include "scenes/mesh/MeshFeatureSet.hpp"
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

void mesh::MeshFrameBuilder::prepare(const SceneFrameData& frame) {
    begin(frame);
    features_.geometry.buildInstances();
    // Page assignment consumes model transforms before pose culling can
    // discard casters that remain visible to the light.
    if (data_.view.features.shadows) features_.shadows.bindInstances();
    features_.frames.prepare(MeshPrepare::Instances, frame);
    const auto occlusion = data_.geometry.occlusion.output(data_.view.currentFrame);
    buildSceneState();
    data_.view.playback = frame.playback;
    features_.frames.prepare(MeshPrepare::SceneState, frame);
    publishInstanceSnapshot(occlusion, frame);
    if (!data_.view.features.depthOnly) prepareLocalTransport(frame);
    features_.frames.prepare(MeshPrepare::Snapshot, frame);
    if (!data_.view.features.depthOnly) features_.geometry.prepareMotion();
    data_.bindings.uniforms.upload(frame.currentFrame, data_.view.staticCamera, static_cast<float>(frame.timeSeconds));
}

// Finalize the lighting flag after the instance bounds and joint poses
// are frozen. The slot upload takes place after all feature preparations.
void mesh::MeshFrameBuilder::prepareLocalTransport(const SceneFrameData& frame) {
    const bool lit = data_.view.settings && data_.view.settings->sceneLightingEnabled;
    if (data_.lighting.indirectLight) {
        data_.lighting.indirectLight->update(data_.view.scene, data_.view.transforms.resolve(data_.view.scene),
                                             frame.deltaSeconds, lit);
        const auto& rows = data_.lighting.indirectLight->rows();
        auto& buffer = data_.lighting.grids.at(frame.currentFrame);
        const auto bytes = rows.size() * sizeof(rows[0]);
        std::memcpy(static_cast<char*>(buffer.mapped) + data_.lighting.indirectLightOffset, rows.data(), bytes);
        data_.device.allocator->flush(buffer, data_.lighting.indirectLightOffset, bytes);
        data_.view.staticCamera.lighting.irradianceDimensionsEnabled[3] += 16.F;
    }
}

void mesh::MeshFrameBuilder::begin(const SceneFrameData& frame) {
    if (frame.sceneSnapshot != nullptr) {
        // GPU resources retain their load-time ordering; runtime nodes and
        // lights are refreshed before uniforms, culling and draw snapshots.
        const auto& srcNodes = frame.sceneSnapshot->nodes;
        const std::uint64_t srcGen = frame.sceneSnapshot->layoutGeneration;
        bool sameNodeLayout = data_.view.scene.nodes.size() == srcNodes.size();
        if (sameNodeLayout && !(srcGen != 0 && srcGen == data_.view.cachedSceneLayoutGeneration)) {
            for (std::size_t i = 0; sameNodeLayout && i < srcNodes.size(); ++i) {
                sameNodeLayout = data_.view.scene.nodes[i].id == srcNodes[i].id &&
                                 data_.view.scene.nodes[i].parentId == srcNodes[i].parentId &&
                                 data_.view.scene.nodes[i].resourceId == srcNodes[i].resourceId;
            }
        }
        if (sameNodeLayout) {
            for (std::size_t i = 0; i < srcNodes.size(); ++i) {
                data_.view.scene.nodes[i].translation = srcNodes[i].translation;
                data_.view.scene.nodes[i].rotation = srcNodes[i].rotation;
                data_.view.scene.nodes[i].scale = srcNodes[i].scale;
                data_.view.scene.nodes[i].visible = srcNodes[i].visible;
                data_.view.scene.nodes[i].objectShadow = srcNodes[i].objectShadow;
                if (data_.view.scene.nodes[i].renderComponents != srcNodes[i].renderComponents)
                    data_.view.scene.nodes[i].renderComponents = srcNodes[i].renderComponents;
            }
            data_.view.scene.layoutGeneration = srcGen;
            data_.view.cachedSceneLayoutGeneration = srcGen;
        } else {
            data_.view.scene.nodes = srcNodes;
            data_.view.scene.layoutGeneration = srcGen;
            data_.view.cachedSceneLayoutGeneration = srcGen;
            data_.geometry.cachedNodeLayoutValid = false;
        }
        data_.view.scene.lights = frame.sceneSnapshot->lights;
        data_.view.scene.reflectionProbe = frame.sceneSnapshot->reflectionProbe;
        if (data_.view.scene.irradianceVolume.variants != frame.sceneSnapshot->irradianceVolume.variants)
            throw std::invalid_argument("Irradiance grid changes require reloading scene resources");
        data_.view.scene.irradianceVolume = frame.sceneSnapshot->irradianceVolume;
    }
    if (frame.renderSettings) data_.view.setSettings(*frame.renderSettings);
    if (data_.bindings.sampling.needsEllipse() && data_.view.settings &&
        (data_.view.settings->antiAliasing == 3 || data_.view.settings->antiAliasing == 4))
        throw std::invalid_argument("coverageTexture ellipse-major requires single-sample spatial rendering");
    data_.view.currentFrame = frame.currentFrame;
    if (data_.surface.surfaceRadiance)
        data_.surface.surfaceRadiance->beginStatisticsFrame(static_cast<unsigned>(data_.view.currentFrame));
    data_.view.cameraPosition = {frame.cameraPosition[0], frame.cameraPosition[1], frame.cameraPosition[2]};
    data_.view.cameraTarget = {frame.cameraTarget[0], frame.cameraTarget[1], frame.cameraTarget[2]};
    data_.view.rotationAngle = frame.rotationAngle;
    data_.view.selectedPrimitiveIndex = frame.selectedPrimitiveIndex;
    data_.view.gizmoTranslation = {frame.gizmoTranslation[0], frame.gizmoTranslation[1], frame.gizmoTranslation[2]};
    data_.view.gizmoRotation = {frame.gizmoRotation[0], frame.gizmoRotation[1], frame.gizmoRotation[2]};
    data_.view.gizmoScale = {frame.gizmoScale[0], frame.gizmoScale[1], frame.gizmoScale[2]};
    data_.view.gizmoActive = frame.gizmoActive;
    data_.view.qaIsolationMode = frame.qaIsolationMode;
    data_.view.qaEffectMode = frame.qaEffectMode;
    data_.view.qaEffectEnabled = frame.qaEffectEnabled;
    data_.view.qaHarnessEnabled = frame.qaHarnessEnabled;
    buildUniformValues(frame);
}

RecordingBufferSet mesh::MeshFrameBuilder::prepareRecordingBuffers(SceneOcclusionPass::Output occlusion) {
    RecordingBufferSet buffers;
    if (occlusion.buffer) {
        buffers.conservativeIndirect = occlusion.buffer->buffer;
        if (const auto* selected = data_.surface.radianceSelection.indirect(data_.view.currentFrame)) {
            buffers.radianceSelectionIndirect = selected->buffer;
            buffers.radianceFastOffset = selected->fastOffset;
        }
        buffers.conservative = data_.geometry.occlusion.takeMapping(data_.view.currentFrame);
    }
    buffers.vertices.reserve(data_.inventory.meshResourceCount());
    buffers.indices.reserve(data_.inventory.meshResourceCount());
    buffers.vertexColors.reserve(data_.inventory.meshResourceCount());
    buffers.multiDrawIndirect = data_.device.multiDrawIndirect;
    buffers.maxDrawIndirectCount = data_.device.maxDrawIndirectCount;
    // A depth camera has one deliberately empty transparency list per mesh.
    const auto mappingCount = data_.view.features.depthOnly ? data_.inventory.meshResourceCount()
                                                            : data_.surface.transparentPrimitivesByMesh.size();
    buffers.transparentPrimitives.resize(mappingCount);
    for (std::size_t key = 0; key < data_.surface.transparentPrimitivesByMesh.size(); ++key) {
        const auto& mesh = data_.inventory.meshes.at(key);
        for (const auto* primitive : data_.surface.transparentPrimitivesByMesh[key])
            buffers.transparentPrimitives[key].push_back(
                static_cast<std::size_t>(primitive - mesh.primitives.data()));
    }
    for (std::uint32_t key = 0; key < data_.inventory.meshResourceCount(); ++key) {
        const auto& streams = data_.inventory.gpu->at(key);
        buffers.vertices.push_back(streams.vertices.buffer);
        buffers.indices.push_back(streams.indices.buffer);
        buffers.vertexColors.push_back(data_.inventory.gpu->colors(key));
    }
    if (data_.surface.gpuTransparentTickets[data_.view.currentFrame])
        buffers.transparentIndices =
            data_.surface.gpuTransparentSort->indices(static_cast<unsigned>(data_.view.currentFrame)).buffer;
    else if (!data_.surface.oitIndexBuffers.empty())
        buffers.transparentIndices = data_.surface.oitIndexBuffers[data_.view.currentFrame].buffer;
    return buffers;
}

void mesh::MeshFrameBuilder::publishInstanceSnapshot(SceneOcclusionPass::Output occlusion, const SceneFrameData& frame) {
    SceneInstanceSnapshot snapshot;
    snapshot.settings = *data_.view.settings;
    auto& policy = snapshot.draw;
    policy.material = data_.view.materialFrame(data_.geometry.motion.enabled());
    policy.timeSeconds = static_cast<float>(frame.timeSeconds);
    const double presentation = frame.simulationPresentationSeconds.value_or(frame.timeSeconds);
    if (!data_.view.features.depthOnly)
        policy.material.emission = data_.inventory.emissionTracks.sample(presentation);
    policy.samples = data_.view.rasterizationSamples;
    policy.width = data_.view.renderWidth;
    policy.screenReflection = data_.reflection.active[data_.view.currentFrame];
    policy.primitiveIds = data_.surface.surfaceRadiance || data_.shadows.history;
    if (SceneReferenceDepthPass::active(data_.surface.referenceCamera).visibility)
        policy.referenceNormalAxes = referencePositionFrameCode(data_.surface.referenceCamera->descriptor().frame);
    policy.opaqueRadiance = data_.surface.opaqueRadianceActive;
    policy.isolation = data_.view.qaIsolationMode;
    policy.effect = data_.view.qaEffectMode;
    policy.effectEnabled = data_.view.qaEffectEnabled;
    if (snapshot.settings.nprLighting.enabled) {
        using Mode = LightShape::CharacterResponse::SpecialMode;
        for (const auto& light : data_.lighting.frameLights.lights()) {
            const auto& response = light.shape.characterResponse;
            if (!response.present || !light.shape.receivers.characters || light.intensity <= 0.F) continue;
            policy.screenRim |= response.specialMode == Mode::ScreenRim;
            policy.materialRim |= response.specialMode == Mode::MaterialRim;
        }
    }
    snapshot.frameIndex = static_cast<std::uint32_t>(data_.view.currentFrame);
    snapshot.gizmo = {data_.view.selectedPrimitiveIndex, data_.view.gizmoActive, data_.view.gizmoTranslation,
                      data_.view.gizmoRotation, data_.view.gizmoScale};
    snapshot.singlePassOpaqueActive = data_.surface.singlePassOpaqueActive;
    snapshot.materialOrigins = data_.surface.materialOriginInstances;
    if ((!data_.surface.singlePassOpaqueActive || data_.geometry.visibilityPrototype) &&
        data_.geometry.gpuCullingFrames[data_.view.currentFrame])
        snapshot.indirectBuffer = data_.geometry.gpuCullingFrames[data_.view.currentFrame]->output().buffer;

    snapshot.visibleIndices.reserve(data_.geometry.visibleInstances.size());
    for (const auto* instance : data_.geometry.visibleInstances)
        snapshot.visibleIndices.push_back(instance->sourceIndex);
    snapshot.buffers = prepareRecordingBuffers(occlusion);

    snapshot.shadowViewSpans.resize(data_.shadows.activeShadowCascades);
    for (std::size_t c = 0; c < data_.shadows.activeShadowCascades; ++c) {
        scene::InstanceSpanBuilder spans(snapshot.shadowViewSpans[c], scene::InstanceSpanBuilder::Facing::TwoSided);
        const std::uint8_t bit = static_cast<std::uint8_t>(1U << c);
        for (std::size_t slot = 0; slot < data_.geometry.sceneInstances.size(); ++slot) {
            if (!data_.geometry.cullingEnabled || (data_.shadows.instanceShadowCascadeMasks[slot] & bit))
                spans.append(data_.geometry.sceneInstances[slot]);
        }
    }
    snapshot.nodeWorldOpacities = std::move(data_.geometry.nodeOpacities);
    // Resolve stable slot names after visibility and material binding. A hidden
    // target contributes no instances until its renderer becomes visible.
    for (const auto& node : data_.view.scene.nodes) {
        const auto* control =
            node.renderComponents ? node.renderComponents->get<scene::MaterialEmission>() : nullptr;
        if (!control || control->slot.empty()) continue;
        // Pure control nodes have no renderable. A hidden renderer cannot drive a live color track.
        if (control->playColorTrack && !node.resourceId.empty() && !node.visible) continue;
        const auto& target = control->targetNode.empty() ? node.id : control->targetNode;
        for (const auto& instance : data_.geometry.sceneInstances) {
            if (instance.nodeId != target) continue;
            const auto& mesh = data_.inventory.meshes.at(instance.meshKey);
            const auto& materials = mesh.materials;
            auto slot = std::find_if(materials.begin(), materials.end(),
                                     [&](const auto& m) { return m.slotId == control->slot; });
            auto index = static_cast<std::uint32_t>(slot - materials.begin());
            if (slot == materials.end()) {
                const auto ids = materialSlotIds(mesh);
                const auto named = std::find(ids.begin(), ids.end(), control->slot);
                if (named == ids.end())
                    throw std::invalid_argument("Unknown material emission slot on " + target + ": " +
                                                control->slot);
                index = static_cast<std::uint32_t>(named - ids.begin());
            }
            const auto tint = data_.view.features.depthOnly ? std::nullopt
                : instanceEmission(materials.at(index), *control, presentation);
            snapshot.emissionGains.bind(instance.sourceIndex, index, control->gain, tint);
        }
    }
    if (data_.view.features.outline) features_.outline.publishMask(snapshot.buffers);
    snapshot.instances = std::move(data_.geometry.sceneInstances);
    snapshot.visibleSpans = std::move(data_.geometry.visibleSpansByMeshKey);
    snapshot.indirectOffsets = std::move(data_.geometry.indirectInstanceOffsets);
    if (data_.view.features.depthOnly)
        snapshot.transparentOffsets.resize(snapshot.instances.size());
    else
        snapshot.transparentOffsets = std::move(data_.surface.transparentIndexOffsets);
    snapshot.objectShadowPages = std::move(data_.shadows.objectShadowPages);
    data_.geometry.snapshot = std::move(snapshot).freeze();
    data_.geometry.visibleInstances.clear();
}

void mesh::MeshFrameBuilder::buildSceneState() {
    data_.view.state.pickables.resize(data_.geometry.sceneInstances.size());
    for (std::size_t i = 0; i < data_.geometry.sceneInstances.size(); ++i) {
        const auto& instance = data_.geometry.sceneInstances[i];
        const auto* mesh = &data_.inventory.meshes.at(instance.meshKey);
        const auto* pose = instance.sourceIndex < data_.geometry.instancePoses.size()
                               ? &data_.geometry.instancePoses[instance.sourceIndex]
                               : nullptr;
        auto& dst = data_.view.state.pickables[i];
        if (dst.node != instance.nodeId) dst.node = instance.nodeId;
        dst.asset = mesh;
        dst.model = instance.model;
        dst.pose = pose ? pose->pose.get() : nullptr;
        dst.morph = pose ? pose->morph : std::array<float, 2>{};
    }
    data_.view.state.asset = &data_.inventory.meshes.front();
    data_.view.state.modelMatrix = data_.view.currentModel.data();
    data_.view.state.selectedPrimitiveIndex = data_.view.selectedPrimitiveIndex;
    data_.view.state.primitiveCount = data_.inventory.meshes.front().primitives.size();
}

} // namespace azurerender
