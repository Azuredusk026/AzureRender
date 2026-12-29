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
    reflection_.planarView.reset();
    if (!reflection_.planar || !lit) return;
    const auto i = *reflection_.planarIndex;
    const auto& node = view_.scene.nodes.at(i);
    const auto* plane = node.renderComponents ? node.renderComponents->get<scene::PlanarReflector>() : nullptr;
    if (!plane) throw std::invalid_argument("Planar reflector layout requires a scene reload");
    if (!node.resourceId.empty() && !node.visible) return;
    auto view = PlanarReflectionView::make(*plane, view_.transforms.resolve(view_.scene).at(i), view_.cameraPosition,
                                           view_.staticCamera.screenReflectionWorldToClip);
    if (!view) return;
    // Empty mirrors still clear their attachments. Do not schedule occluder
    // draws or fetch a zero-coverage texture when every marked source is out.
    if (plane->markedOnly) {
        const auto& instances = skin_.snapshot->instances;
        if (std::none_of(instances.begin(), instances.end(), [&](const auto& instance) {
                const auto& box = instance.worldBounds;
                return reflection_.planarSources.includes(instance.nodeId) && view->accepts(box.minimum, box.maximum);
            })) return;
    }
    reflection_.planarView = *view;
    view_.staticCamera.planar = view->parameters;
    std::memcpy(camera + offsetof(mesh::UniformBufferObject, planar), &view_.staticCamera.planar, sizeof(view_.staticCamera.planar));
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
    if (frame.renderSettings != nullptr) {
        view_.frameSettings = *frame.renderSettings;
        view_.settings = &view_.frameSettings;
    }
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
    if (screenReflectionPrepared()) publishScreenReflectionOutput(static_cast<unsigned>(view_.currentFrame));
    rebuildSceneInstances(frame);
    shadowFeature_.prepare(frame);
    prepareTransparentIndices();
    const auto meshForOcclusion = [this](std::size_t key) -> const LoadedAsset& { return inventory_.meshes.at(key); };
    const auto poseForOcclusion = [&poses = skin_.instancePoses](std::size_t index) {
        const auto& pose = poses.at(index);
        if (!pose.pose) throw std::invalid_argument("Missing occlusion pose");
        return SceneOcclusionPass::Pose{*pose.pose, pose.morph};
    };
    skin_.occlusion.prepare(
        view_.currentFrame, view_.settings->sceneLightingEnabled && !view_.gizmoActive && !surface_.singlePassOpaqueActive,
        bindings_.shaderDirectory,
        {skin_.sceneInstances, skin_.visibleInstances, skin_.visibleSpansByMeshKey, inventory_.loadedBindPoses, skin_.conservativeClipMatrices,
         inventory_.meshResourceCount(), SceneOcclusionPass::Lookup<const LoadedAsset&>(meshForOcclusion),
         SceneOcclusionPass::Lookup<SceneOcclusionPass::Pose>(poseForOcclusion),
         view_.settings->characterPresentation.platformEnabled});
    const auto occlusion = skin_.occlusion.output(view_.currentFrame);
    if (surface_.radianceSelection.enabled()) {
        surface_.radianceSelection.prepare(view_.currentFrame, occlusion.buffer, occlusion.capacity, occlusion.count,
                                   view_.settings->screenSpaceReflection, view_.settings->sceneLightingEnabled,
                                   view_.qaIsolationMode, view_.qaEffectMode);
    }
    buildSceneState();
    view_.playback = frame.playback;
    publishInstanceSnapshot(frame, occlusion);
    if (reflection_.planar || lighting_.indirectLight) prepareLocalTransport(frame);
    prepareMotion();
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
    buffers.transparentPrimitives.resize(surface_.transparentPrimitivesByMesh.size());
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

void CharacterSceneRenderer::publishInstanceSnapshot(const SceneFrameData& frame,
                                                     SceneOcclusionPass::Output occlusion) {
    SceneInstanceSnapshot snapshot;
    snapshot.settings = *view_.settings;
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
    auto& nodeOpacities = snapshot.nodeWorldOpacities;
    const bool fade = !frame.fadingTarget.empty() && frame.targetOpacity < 1.F;
    const auto hasOpacity = [&](const auto& instance) {
        const auto& values = skin_.instancePoses.at(instance.sourceIndex).pose->nodeWorldOpacities;
        return std::any_of(values.begin(), values.end(), [](float value) { return value != 1.F; });
    };
    if (fade || std::any_of(skin_.sceneInstances.begin(), skin_.sceneInstances.end(), hasOpacity)) {
        nodeOpacities.reserve(skin_.sceneInstances.size());
        for (const auto& instance : skin_.sceneInstances) {
            nodeOpacities.push_back(skin_.instancePoses.at(instance.sourceIndex).pose->nodeWorldOpacities);
            if (fade && instance.nodeId == frame.fadingTarget)
                for (float& opacity : nodeOpacities.back())
                    opacity *= std::clamp(frame.targetOpacity, 0.F, 1.F);
        }
    }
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
    prepareOutlineMaskResources(nodeOpacities, snapshot.buffers);
    snapshot.instances = std::move(skin_.sceneInstances);
    snapshot.visibleSpans = std::move(skin_.visibleSpansByMeshKey);
    snapshot.indirectOffsets = std::move(skin_.indirectInstanceOffsets);
    snapshot.transparentOffsets = std::move(surface_.transparentIndexOffsets);
    snapshot.objectShadowPages = std::move(shadows_.objectShadowPages);
    skin_.snapshot = std::move(snapshot).freeze();
    skin_.visibleInstances.clear();
}

SceneMaterialFrame CharacterSceneRenderer::materialFrame() const noexcept {
    const bool temporal = reflection_.motion.enabled() && view_.settings && view_.settings->antiAliasing == 3 &&
                          view_.state.temporalFrame;
    return {temporal && view_.state.temporalFrame->previous.has_value(),
            temporal || view_.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT};
}

void CharacterSceneRenderer::prepareTemporalFrame(const SceneFrameData& frame) {
    const auto sampling =
        reflection_.motion.prepareView({frame.swapchainWidth, frame.swapchainHeight, view_.temporalSceneGeneration,
                             static_cast<std::uint64_t>(frame.camera.source), view_.projectionMatrix, view_.viewMatrix,
                             view_.settings->grade.exposureEv, view_.settings->antiAliasing == 3},
                            view_.state.temporalFrame);
    view_.samplingProjectionMatrix = sampling.projection;
    view_.samplingJitter = sampling.jitter;
}

void CharacterSceneRenderer::initializeMotion(const RenderContext& context) {
    reflection_.motion.initialize(*device_.rhi, *device_.allocator,
                       {context.motionOutput, reflection_.ownedMotion.get(), bindings_.shaderDirectory,
                        totalMaterialCount(), static_cast<unsigned>(mesh::kMaxFramesInFlight), bindings_.sampling.needsEllipse(),
                        context.faceCullingEnabled, context.depthTestEnabled});
}

void CharacterSceneRenderer::invalidateTemporalHistory() noexcept {
    surface_.staticDraws.invalidate();
    reflection_.motion.clearHistory(view_.state.temporalFrame);
    surface_.referencePass.abandon();
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
    view_.samplingJitter = {};
}

void CharacterSceneRenderer::onFrameSubmitted(std::uint64_t submission) noexcept {
    if (surface_.staticOpaqueDeclared)
        surface_.staticDraws.submit(submission);
    else
        surface_.staticDraws.invalidate();
    surface_.staticOpaqueDeclared = false;
    commitSkinningOutputs(submission);
    shadowFeature_.onFrameSubmitted(submission);
    surface_.referencePass.submit(submission);
    if (reflection_.motion.submit(submission, view_.state.temporalFrame) && reflection_.pendingSlot &&
        submission > reflection_.historySubmission) {
        reflection_.historySlot = *reflection_.pendingSlot;
        reflection_.historySubmission = submission;
        if (reflection_.pendingView) {
            reflection_.historyView = *reflection_.pendingView;
            reflection_.historyJitterUv = reflection_.pendingJitterUv;
        }
    }
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
}

void CharacterSceneRenderer::onFrameAbandoned() noexcept {
    surface_.staticDraws.abandon();
    surface_.staticOpaqueDeclared = false;
    abandonSkinningOutputs();
    shadowFeature_.onFrameAbandoned();
    surface_.referencePass.abandon();
    reflection_.motion.abandon(view_.state.temporalFrame);
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
}

void CharacterSceneRenderer::prepareMotion() {
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
    reflection_.historyValid[view_.currentFrame] = false;
    reflection_.motionUvOffsets[view_.currentFrame] = {};
    reflection_.inputSubmissions[view_.currentFrame] = 0;
    if (!reflection_.motion.enabled() || !skin_.snapshot) return;
    const auto mesh = [this](std::size_t key) -> const LoadedAsset& { return inventory_.meshes.at(key); };
    const auto pose = [&poses = skin_.instancePoses](std::size_t index) {
        const auto& source = poses.at(index);
        if (!source.pose) throw std::invalid_argument("Missing motion pose");
        return SceneMotionPass::Pose{*source.pose, source.morph};
    };
    reflection_.motion.prepare({*skin_.snapshot, *inventory_.gpu, inventory_.materials, inventory_.loadedBindPoses, skin_.morphGpuMeshes,
                     SceneMotionPass::Lookup<const LoadedAsset&>(mesh),
                     SceneMotionPass::Lookup<SceneMotionPass::Pose>(pose)},
                    {static_cast<unsigned>(view_.currentFrame),
                     skin_.instanceBuffers.at(view_.currentFrame),
                     skin_.jointBuffers.at(view_.currentFrame),
                     skin_.morphWeightBuffers.at(view_.currentFrame),
                     skin_.morphTargetBuffer,
                     outline_.projectionEnabled ? outline_.projection.get() : nullptr,
                     {outline_.masks[view_.currentFrame].view, outline_.masks[view_.currentFrame].sampler},
                     view_.cameraPosition,
                     materialFrame()});
}

bool CharacterSceneRenderer::prepareGpuTransparentIndices(std::size_t total, const Vector3& forward) {
    surface_.gpuTransparentInstances.clear();
    std::uint64_t vertices = 0;
    for (const auto& instance : skin_.sceneInstances) {
        const auto& topology = surface_.transparentTopologies[instance.meshKey];
        if (topology.vertices.empty()) continue;
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        vertices += topology.vertices.size();
        surface_.gpuTransparentInstances.push_back(
            {instance.meshKey, instance.model, pose.pose.get(), pose.jointBase, pose.morph});
    }
    if (vertices < 16384 || total / 3 < 4096) {
        surface_.gpuTransparentFallback = "below-gpu-work-threshold";
        return false;
    }
    const auto fail = [&](const std::string& reason) {
        if (surface_.gpuTransparentFallback != reason)
            RuntimeDiagnostics::instance().print("render", "GPU transparent preparation fallback: " + reason);
        surface_.gpuTransparentFallback = reason;
        return false;
    };
    if (!surface_.gpuTransparentSort && !surface_.gpuTransparentAttempted) {
        surface_.gpuTransparentAttempted = true;
        try {
            const auto capacity = [](std::uint64_t value, std::uint32_t maximum) {
                if (value > maximum) throw std::length_error("Transparent workload exceeds GPU capacity");
                const auto requested = std::min<std::uint64_t>(maximum, value * 2);
                std::uint32_t result = 1;
                while (result < requested) result *= 2;
                return result;
            };
            GpuTransparentSortLimits limits;
            limits.vertices = capacity(vertices, 1048576);
            limits.triangles = capacity(total / 3, 1048576);
            limits.instances = capacity(surface_.gpuTransparentInstances.size(), 65536);
            limits.slots = static_cast<unsigned>(mesh::kMaxFramesInFlight);
            GpuTransparentSortShaders shaders{
                readBinaryFile(bindings_.shaderDirectory + "/transparent_deform.comp.spv"),
                readBinaryFile(bindings_.shaderDirectory + "/transparent_depth_keys.comp.spv"),
                readBinaryFile(bindings_.shaderDirectory + "/transparent_index_scatter.comp.spv"),
                readBinaryFile(bindings_.shaderDirectory + "/stable_key_sort.comp.spv")};
            std::vector<GpuTransparentSortGeometry> sources;
            sources.reserve(surface_.transparentTopologies.size());
            for (std::size_t key = 0; key < surface_.transparentTopologies.size(); ++key) {
                const auto& mesh = inventory_.meshes.at(key);
                sources.push_back({&mesh, &surface_.transparentTopologies[key]});
            }
            surface_.gpuTransparentSort = std::make_unique<GpuTransparentIndexSort>(*device_.rhi, sources, limits, shaders);
            RuntimeDiagnostics::instance().print("render", "GPU transparent preparation initialized: bytes=" +
                                                               std::to_string(surface_.gpuTransparentSort->bytes()));
        } catch (const std::exception& error) {
            return fail(error.what());
        }
    }
    if (!surface_.gpuTransparentSort) return false;
    for (std::size_t key = 0; key < surface_.transparentTopologies.size(); ++key) {
        const auto& mesh = inventory_.meshes.at(key);
        if (!surface_.gpuTransparentSort->matchesGeometry(static_cast<unsigned>(key), mesh, surface_.transparentTopologies[key]))
            return fail("Transparent topology requires a source reload");
    }
    try {
        surface_.gpuTransparentTickets[view_.currentFrame] =
            surface_.gpuTransparentSort->prepare(static_cast<unsigned>(view_.currentFrame), skin_.jointBuffers[view_.currentFrame],
                                         surface_.gpuTransparentInstances, view_.cameraPosition, forward);
        surface_.gpuTransparentFallback.clear();
        return true;
    } catch (const std::exception& error) {
        return fail(error.what());
    }
}

void CharacterSceneRenderer::prepareTransparentIndices() {
    surface_.gpuTransparentTickets[view_.currentFrame].reset();
    const std::size_t meshCount = inventory_.meshes.size();
    if (!surface_.transparentMeshCacheValid || surface_.transparentPrimitivesByMesh.size() != meshCount ||
        surface_.transparentTopologies.size() != meshCount) {
        surface_.transparentPrimitivesByMesh.assign(meshCount, {});
        surface_.transparentIndexCountByMesh.assign(meshCount, 0);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = inventory_.meshes.at(key);
            for (const auto& primitive : mesh.primitives)
                if (mesh.materials[primitive.materialIndex].alphaMode == AssetAlphaMode::Blend &&
                    !opaqueSurfaceOverlay(mesh.materials[primitive.materialIndex])) {
                    surface_.transparentPrimitivesByMesh[key].push_back(&primitive);
                    surface_.transparentIndexCountByMesh[key] += primitive.indexCount;
                }
        }
        surface_.transparentTopologies.resize(meshCount);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = inventory_.meshes.at(key);
            const auto& primitives = surface_.transparentPrimitivesByMesh[key];
            auto& topology = surface_.transparentTopologies[key];
            bool matches = topology.prepared && topology.sourceIndices == mesh.indices.data() &&
                           topology.sourceIndexCount == mesh.indices.size() &&
                           topology.sourceVertexCount == mesh.vertices.size() &&
                           topology.primitives.size() == primitives.size();
            for (std::size_t i = 0; matches && i < primitives.size(); ++i)
                matches = topology.primitives[i].range.firstIndex == primitives[i]->firstIndex &&
                          topology.primitives[i].range.indexCount == primitives[i]->indexCount;
            if (!matches) {
                std::vector<TransparentPrimitiveRange> ranges;
                ranges.reserve(primitives.size());
                for (const auto* primitive : primitives)
                    ranges.push_back({primitive->firstIndex, primitive->indexCount});
                topology = prepareTransparentTopology(mesh.indices, mesh.vertices.size(), ranges);
            }
        }
        surface_.transparentMeshCacheValid = true;
    }
    surface_.transparentIndexOffsets.assign(skin_.sceneInstances.size(), 0);
    std::size_t total = 0;
    for (const auto& instance : skin_.sceneInstances) {
        surface_.transparentIndexOffsets[instance.sourceIndex] = total;
        total += surface_.transparentIndexCountByMesh[instance.meshKey];
    }
    surface_.transparentDrawsPrepared = total != 0;
    if (total == 0) {
        surface_.gpuTransparentFallback = "no-transparent-work";
        return;
    }
    const Vector3 cameraForward = normalize(subtract(view_.cameraTarget, view_.cameraPosition));
    if (prepareGpuTransparentIndices(total, cameraForward)) return;
    // Only the CPU sorter needs host-visible indices. Grow the retired
    // frame slot to the exact demand of every mesh instance, then reuse it.
    surface_.oitIndexBuffers.resize(mesh::kMaxFramesInFlight);
    auto& buffer = surface_.oitIndexBuffers.at(view_.currentFrame);
    if (buffer.size < total * sizeof(std::uint32_t)) {
        device_.allocator->destroyBuffer(buffer);
        buffer = device_.allocator->createBuffer(total * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    }
    for (const auto& instance : skin_.sceneInstances) {
        const auto& mesh = inventory_.meshes.at(instance.meshKey);
        const auto& transparentPrimitives = surface_.transparentPrimitivesByMesh[instance.meshKey];
        if (transparentPrimitives.empty()) continue;
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        auto* output =
            static_cast<std::uint32_t*>(buffer.mapped) + surface_.transparentIndexOffsets[instance.sourceIndex];
        writeSortedTransparentIndices(
            surface_.transparentTopologies[instance.meshKey],
            [&](std::uint32_t index) {
                return transformPosition(instance.model,
                                         deformedVertexPosition(mesh, index, pose.pose.get(), pose.morph));
            },
            view_.cameraPosition, cameraForward, output, surface_.transparencyScratch, device_.preparationWorkers);
    }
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
