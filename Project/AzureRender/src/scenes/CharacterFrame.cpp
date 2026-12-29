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
    const bool lit = renderSettings_ && renderSettings_->sceneLightingEnabled;
    auto* camera = static_cast<char*>(uniformBuffers_.at(frame.currentFrame).mapped);
    if (indirectLight_) {
        indirectLight_->update(scene_, sceneTransforms_.resolve(scene_), frame.deltaSeconds, lit);
        const auto& rows = indirectLight_->rows();
        auto& buffer = irradianceFrameBuffers_.at(frame.currentFrame);
        const auto bytes = rows.size() * sizeof(rows[0]);
        std::memcpy(static_cast<char*>(buffer.mapped) + indirectLightOffset_, rows.data(), bytes);
        allocator_->flush(buffer, indirectLightOffset_, bytes);
        auto& dimensions = staticCamera_.irradianceDimensionsEnabled;
        dimensions[3] += 16.F;
        std::memcpy(camera + offsetof(UniformBufferObject, irradianceDimensionsEnabled),
                    &dimensions, sizeof(dimensions));
    }
    planarView_.reset();
    if (!planar_ || !lit) return;
    const auto i = *planarIndex_;
    const auto& node = scene_.nodes.at(i);
    const auto* plane = node.renderComponents ? node.renderComponents->get<scene::PlanarReflector>() : nullptr;
    if (!plane) throw std::invalid_argument("Planar reflector layout requires a scene reload");
    if (!node.resourceId.empty() && !node.visible) return;
    auto view = PlanarReflectionView::make(*plane, sceneTransforms_.resolve(scene_).at(i), cameraPosition_,
                                           staticCamera_.screenReflectionWorldToClip);
    if (!view) return;
    // Empty mirrors still clear their attachments. Do not schedule occluder
    // draws or fetch a zero-coverage texture when every marked source is out.
    if (plane->markedOnly) {
        const auto& instances = instanceSnapshot_->instances;
        if (std::none_of(instances.begin(), instances.end(), [&](const auto& instance) {
                const auto& box = instance.worldBounds;
                return planarSources_.includes(instance.nodeId) && view->accepts(box.minimum, box.maximum);
            })) return;
    }
    planarView_ = *view;
    staticCamera_.planar = view->parameters;
    std::memcpy(camera + offsetof(UniformBufferObject, planar), &staticCamera_.planar, sizeof(staticCamera_.planar));
}

void CharacterSceneRenderer::updateFrame(const SceneFrameData& frame) {
    if (frame.sceneSnapshot != nullptr) {
        // GPU resources retain their load-time ordering; runtime nodes and
        // lights are refreshed before uniforms, culling and draw snapshots.
        const auto& srcNodes = frame.sceneSnapshot->nodes;
        const std::uint64_t srcGen = frame.sceneSnapshot->layoutGeneration;
        bool sameNodeLayout = scene_.nodes.size() == srcNodes.size();
        if (sameNodeLayout && !(srcGen != 0 && srcGen == cachedSceneLayoutGeneration_)) {
            for (std::size_t i = 0; sameNodeLayout && i < srcNodes.size(); ++i) {
                sameNodeLayout = scene_.nodes[i].id == srcNodes[i].id &&
                                 scene_.nodes[i].parentId == srcNodes[i].parentId &&
                                 scene_.nodes[i].resourceId == srcNodes[i].resourceId;
            }
        }
        if (sameNodeLayout) {
            for (std::size_t i = 0; i < srcNodes.size(); ++i) {
                scene_.nodes[i].translation = srcNodes[i].translation;
                scene_.nodes[i].rotation = srcNodes[i].rotation;
                scene_.nodes[i].scale = srcNodes[i].scale;
                scene_.nodes[i].visible = srcNodes[i].visible;
                scene_.nodes[i].objectShadow = srcNodes[i].objectShadow;
                if (scene_.nodes[i].renderComponents != srcNodes[i].renderComponents)
                    scene_.nodes[i].renderComponents = srcNodes[i].renderComponents;
            }
            scene_.layoutGeneration = srcGen;
            cachedSceneLayoutGeneration_ = srcGen;
        } else {
            scene_.nodes = srcNodes;
            scene_.layoutGeneration = srcGen;
            cachedSceneLayoutGeneration_ = srcGen;
            cachedNodeLayoutValid_ = false;
        }
        scene_.lights = frame.sceneSnapshot->lights;
        scene_.reflectionProbe = frame.sceneSnapshot->reflectionProbe;
        if (scene_.irradianceVolume.variants != frame.sceneSnapshot->irradianceVolume.variants)
            throw std::invalid_argument("Irradiance grid changes require reloading scene resources");
        scene_.irradianceVolume = frame.sceneSnapshot->irradianceVolume;
    }
    if (frame.renderSettings != nullptr) {
        frameRenderSettings_ = *frame.renderSettings;
        renderSettings_ = &frameRenderSettings_;
    }
    if (sampling_.needsEllipse() && renderSettings_ &&
        (renderSettings_->antiAliasing == 3 || renderSettings_->antiAliasing == 4))
        throw std::invalid_argument("coverageTexture ellipse-major requires single-sample spatial rendering");
    currentFrame_ = frame.currentFrame;
    if (surfaceRadiance_) surfaceRadiance_->beginStatisticsFrame(static_cast<unsigned>(currentFrame_));
    cameraPosition_ = {frame.cameraPosition[0], frame.cameraPosition[1], frame.cameraPosition[2]};
    cameraTarget_ = {frame.cameraTarget[0], frame.cameraTarget[1], frame.cameraTarget[2]};
    rotationAngle_ = frame.rotationAngle;
    selectedPrimitiveIndex_ = frame.selectedPrimitiveIndex;
    gizmoTranslation_ = {frame.gizmoTranslation[0], frame.gizmoTranslation[1], frame.gizmoTranslation[2]};
    gizmoRotation_ = {frame.gizmoRotation[0], frame.gizmoRotation[1], frame.gizmoRotation[2]};
    gizmoScale_ = {frame.gizmoScale[0], frame.gizmoScale[1], frame.gizmoScale[2]};
    gizmoActive_ = frame.gizmoActive;
    qaIsolationMode_ = frame.qaIsolationMode;
    qaEffectMode_ = frame.qaEffectMode;
    qaEffectEnabled_ = frame.qaEffectEnabled;
    qaHarnessEnabled_ = frame.qaHarnessEnabled;
    updateUniformBuffer(frame);
    if (screenReflectionPrepared()) publishScreenReflectionOutput(static_cast<unsigned>(currentFrame_));
    rebuildSceneInstances(frame);
    prepareShadowHistory();
    prepareTransparentIndices();
    const auto meshForOcclusion = [this](std::size_t key) -> const LoadedAsset& { return sceneMeshes_.at(key); };
    const auto poseForOcclusion = [&poses = instancePoses_](std::size_t index) {
        const auto& pose = poses.at(index);
        if (!pose.pose) throw std::invalid_argument("Missing occlusion pose");
        return SceneOcclusionPass::Pose{*pose.pose, pose.morph};
    };
    occlusion_.prepare(
        currentFrame_, renderSettings_->sceneLightingEnabled && !gizmoActive_ && !singlePassOpaqueActive_,
        shaderDirectory_,
        {sceneInstances_, visibleInstances_, visibleSpansByMeshKey_, loadedBindPoses_, conservativeClipMatrices_,
         meshResourceCount(), SceneOcclusionPass::Lookup<const LoadedAsset&>(meshForOcclusion),
         SceneOcclusionPass::Lookup<SceneOcclusionPass::Pose>(poseForOcclusion),
         renderSettings_->characterPresentation.platformEnabled});
    const auto occlusion = occlusion_.output(currentFrame_);
    if (radianceSelection_.enabled()) {
        radianceSelection_.prepare(currentFrame_, occlusion.buffer, occlusion.capacity, occlusion.count,
                                   renderSettings_->screenSpaceReflection, renderSettings_->sceneLightingEnabled,
                                   qaIsolationMode_, qaEffectMode_);
    }
    buildSceneState();
    displayedPlayback_ = frame.playback;
    publishInstanceSnapshot(frame, occlusion);
    if (planar_ || indirectLight_) prepareLocalTransport(frame);
    prepareMotion();
}

RecordingBufferSet CharacterSceneRenderer::prepareRecordingBuffers(SceneOcclusionPass::Output occlusion) {
    RecordingBufferSet buffers;
    if (occlusion.buffer) {
        buffers.conservativeIndirect = occlusion.buffer->buffer;
        if (const auto* selected = radianceSelection_.indirect(currentFrame_)) {
            buffers.radianceSelectionIndirect = selected->buffer;
            buffers.radianceFastOffset = selected->fastOffset;
        }
        buffers.conservative = occlusion_.takeMapping(currentFrame_);
    }
    buffers.vertices.reserve(meshResourceCount());
    buffers.indices.reserve(meshResourceCount());
    buffers.vertexColors.reserve(meshResourceCount());
    buffers.multiDrawIndirect = multiDrawIndirect_;
    buffers.maxDrawIndirectCount = maxDrawIndirectCount_;
    buffers.transparentPrimitives.resize(transparentPrimitivesByMesh_.size());
    for (std::size_t key = 0; key < transparentPrimitivesByMesh_.size(); ++key) {
        const auto& mesh = sceneMeshes_.at(key);
        for (const auto* primitive : transparentPrimitivesByMesh_[key])
            buffers.transparentPrimitives[key].push_back(
                static_cast<std::size_t>(primitive - mesh.primitives.data()));
    }
    for (std::uint32_t key = 0; key < meshResourceCount(); ++key) {
        const auto& streams = meshes_->at(key);
        buffers.vertices.push_back(streams.vertices.buffer);
        buffers.indices.push_back(streams.indices.buffer);
        buffers.vertexColors.push_back(meshes_->colors(key));
    }
    if (gpuTransparentTickets_[currentFrame_])
        buffers.transparentIndices = gpuTransparentSort_->indices(static_cast<unsigned>(currentFrame_)).buffer;
    else if (!oitIndexBuffers_.empty())
        buffers.transparentIndices = oitIndexBuffers_[currentFrame_].buffer;
    return buffers;
}

void CharacterSceneRenderer::publishInstanceSnapshot(const SceneFrameData& frame,
                                                     SceneOcclusionPass::Output occlusion) {
    SceneInstanceSnapshot snapshot;
    snapshot.settings = *renderSettings_;
    snapshot.frameIndex = static_cast<std::uint32_t>(currentFrame_);
    snapshot.gizmo = {selectedPrimitiveIndex_, gizmoActive_, gizmoTranslation_, gizmoRotation_, gizmoScale_};
    snapshot.singlePassOpaqueActive = singlePassOpaqueActive_;
    snapshot.materialOrigins = materialOriginInstances_;
    if ((!singlePassOpaqueActive_ || visibilityPrototype_) && gpuCullingFrames_[currentFrame_])
        snapshot.indirectBuffer = gpuCullingFrames_[currentFrame_]->output().buffer;

    snapshot.visibleIndices.reserve(visibleInstances_.size());
    for (const auto* instance : visibleInstances_)
        snapshot.visibleIndices.push_back(instance->sourceIndex);
    snapshot.buffers = prepareRecordingBuffers(occlusion);

    snapshot.shadowViewSpans.resize(activeShadowCascades_);
    for (std::size_t c = 0; c < activeShadowCascades_; ++c) {
        scene::InstanceSpanBuilder spans(snapshot.shadowViewSpans[c],
                                         scene::InstanceSpanBuilder::Facing::TwoSided);
        const std::uint8_t bit = static_cast<std::uint8_t>(1U << c);
        for (std::size_t slot = 0; slot < sceneInstances_.size(); ++slot) {
            if (!cullingEnabled_ || (instanceShadowCascadeMasks_[slot] & bit)) spans.append(sceneInstances_[slot]);
        }
    }
    auto& nodeOpacities = snapshot.nodeWorldOpacities;
    const bool fade = !frame.fadingTarget.empty() && frame.targetOpacity < 1.F;
    const auto hasOpacity = [&](const auto& instance) {
        const auto& values = instancePoses_.at(instance.sourceIndex).pose->nodeWorldOpacities;
        return std::any_of(values.begin(), values.end(), [](float value) { return value != 1.F; });
    };
    if (fade || std::any_of(sceneInstances_.begin(), sceneInstances_.end(), hasOpacity)) {
        nodeOpacities.reserve(sceneInstances_.size());
        for (const auto& instance : sceneInstances_) {
            nodeOpacities.push_back(instancePoses_.at(instance.sourceIndex).pose->nodeWorldOpacities);
            if (fade && instance.nodeId == frame.fadingTarget)
                for (float& opacity : nodeOpacities.back())
                    opacity *= std::clamp(frame.targetOpacity, 0.F, 1.F);
        }
    }
    // Resolve stable slot names after visibility and material binding. A hidden
    // target contributes no instances until its renderer becomes visible.
    for (const auto& node : scene_.nodes) {
        const auto* control = node.renderComponents ? node.renderComponents->get<scene::MaterialEmission>() : nullptr;
        if (!control || control->slot.empty()) continue;
        const auto& target = control->targetNode.empty() ? node.id : control->targetNode;
        for (const auto& instance : sceneInstances_) {
            if (instance.nodeId != target) continue;
            const auto& mesh = sceneMeshes_.at(instance.meshKey);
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
    snapshot.instances = std::move(sceneInstances_);
    snapshot.visibleSpans = std::move(visibleSpansByMeshKey_);
    snapshot.indirectOffsets = std::move(indirectInstanceOffsets_);
    snapshot.transparentOffsets = std::move(transparentIndexOffsets_);
    snapshot.objectShadowPages = std::move(objectShadowPages_);
    instanceSnapshot_ = std::move(snapshot).freeze();
    visibleInstances_.clear();
}

SceneMaterialFrame CharacterSceneRenderer::materialFrame() const noexcept {
    const bool temporal = motion_.enabled() && renderSettings_ && renderSettings_->antiAliasing == 3 &&
                          state_.temporalFrame;
    return {temporal && state_.temporalFrame->previous.has_value(),
            temporal || rasterizationSamples_ != VK_SAMPLE_COUNT_1_BIT};
}

void CharacterSceneRenderer::prepareTemporalFrame(const SceneFrameData& frame) {
    const auto sampling =
        motion_.prepareView({frame.swapchainWidth, frame.swapchainHeight, temporalSceneGeneration_,
                             static_cast<std::uint64_t>(frame.camera.source), projectionMatrix_, viewMatrix_,
                             renderSettings_->grade.exposureEv, renderSettings_->antiAliasing == 3},
                            state_.temporalFrame);
    samplingProjectionMatrix_ = sampling.projection;
    samplingJitter_ = sampling.jitter;
}

void CharacterSceneRenderer::initializeMotion(const RenderContext& context) {
    motion_.initialize(*rhi_, *allocator_,
                       {context.motionOutput, reflectionOwnedMotion_.get(), shaderDirectory_,
                        totalMaterialCount(), static_cast<unsigned>(kMaxFramesInFlight), sampling_.needsEllipse(),
                        context.faceCullingEnabled, context.depthTestEnabled});
}

void CharacterSceneRenderer::invalidateTemporalHistory() noexcept {
    staticDraws_.invalidate();
    motion_.clearHistory(state_.temporalFrame);
    referencePass_.abandon();
    reflectionPendingSlot_.reset();
    reflectionPendingView_.reset();
    samplingJitter_ = {};
}

void CharacterSceneRenderer::onFrameSubmitted(std::uint64_t submission) noexcept {
    if (staticOpaqueDeclared_)
        staticDraws_.submit(submission);
    else
        staticDraws_.invalidate();
    staticOpaqueDeclared_ = false;
    commitSkinningOutputs(submission);
    commitShadowHistory(submission);
    referencePass_.submit(submission);
    if (motion_.submit(submission, state_.temporalFrame) && reflectionPendingSlot_ &&
        submission > reflectionHistorySubmission_) {
        reflectionHistorySlot_ = *reflectionPendingSlot_;
        reflectionHistorySubmission_ = submission;
        if (reflectionPendingView_) {
            reflectionHistoryView_ = *reflectionPendingView_;
            reflectionHistoryJitterUv_ = reflectionPendingJitterUv_;
        }
    }
    reflectionPendingSlot_.reset();
    reflectionPendingView_.reset();
}

void CharacterSceneRenderer::onFrameAbandoned() noexcept {
    staticDraws_.abandon();
    staticOpaqueDeclared_ = false;
    abandonSkinningOutputs();
    cancelShadowHistory();
    referencePass_.abandon();
    motion_.abandon(state_.temporalFrame);
    reflectionPendingSlot_.reset();
    reflectionPendingView_.reset();
}

void CharacterSceneRenderer::prepareMotion() {
    reflectionPendingSlot_.reset();
    reflectionPendingView_.reset();
    reflectionHistoryValid_[currentFrame_] = false;
    reflectionMotionUvOffsets_[currentFrame_] = {};
    reflectionInputSubmissions_[currentFrame_] = 0;
    if (!motion_.enabled() || !instanceSnapshot_) return;
    const auto mesh = [this](std::size_t key) -> const LoadedAsset& { return sceneMeshes_.at(key); };
    const auto pose = [&poses = instancePoses_](std::size_t index) {
        const auto& source = poses.at(index);
        if (!source.pose) throw std::invalid_argument("Missing motion pose");
        return SceneMotionPass::Pose{*source.pose, source.morph};
    };
    motion_.prepare({*instanceSnapshot_, *meshes_, materialTable_, loadedBindPoses_, morphGpuMeshes_,
                     SceneMotionPass::Lookup<const LoadedAsset&>(mesh),
                     SceneMotionPass::Lookup<SceneMotionPass::Pose>(pose)},
                    {static_cast<unsigned>(currentFrame_),
                     instanceBuffers_.at(currentFrame_),
                     jointBuffers_.at(currentFrame_),
                     morphWeightBuffers_.at(currentFrame_),
                     morphTargetBuffer_,
                     outlineProjectionEnabled_ ? outlineProjection_.get() : nullptr,
                     {outlineMasks_[currentFrame_].view, outlineMasks_[currentFrame_].sampler},
                     cameraPosition_,
                     materialFrame()});
}

bool CharacterSceneRenderer::prepareGpuTransparentIndices(std::size_t total, const Vector3& forward) {
    gpuTransparentInstances_.clear();
    std::uint64_t vertices = 0;
    for (const auto& instance : sceneInstances_) {
        const auto& topology = transparentTopologies_[instance.meshKey];
        if (topology.vertices.empty()) continue;
        const auto& pose = instancePoses_.at(instance.sourceIndex);
        vertices += topology.vertices.size();
        gpuTransparentInstances_.push_back(
            {instance.meshKey, instance.model, pose.pose.get(), pose.jointBase, pose.morph});
    }
    if (vertices < 16384 || total / 3 < 4096) {
        gpuTransparentFallback_ = "below-gpu-work-threshold";
        return false;
    }
    const auto fail = [&](const std::string& reason) {
        if (gpuTransparentFallback_ != reason)
            RuntimeDiagnostics::instance().print("render", "GPU transparent preparation fallback: " + reason);
        gpuTransparentFallback_ = reason;
        return false;
    };
    if (!gpuTransparentSort_ && !gpuTransparentAttempted_) {
        gpuTransparentAttempted_ = true;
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
            limits.instances = capacity(gpuTransparentInstances_.size(), 65536);
            limits.slots = static_cast<unsigned>(kMaxFramesInFlight);
            GpuTransparentSortShaders shaders{
                readBinaryFile(shaderDirectory_ + "/transparent_deform.comp.spv"),
                readBinaryFile(shaderDirectory_ + "/transparent_depth_keys.comp.spv"),
                readBinaryFile(shaderDirectory_ + "/transparent_index_scatter.comp.spv"),
                readBinaryFile(shaderDirectory_ + "/stable_key_sort.comp.spv")};
            std::vector<GpuTransparentSortGeometry> sources;
            sources.reserve(transparentTopologies_.size());
            for (std::size_t key = 0; key < transparentTopologies_.size(); ++key) {
                const auto& mesh = sceneMeshes_.at(key);
                sources.push_back({&mesh, &transparentTopologies_[key]});
            }
            gpuTransparentSort_ = std::make_unique<GpuTransparentIndexSort>(*rhi_, sources, limits, shaders);
            RuntimeDiagnostics::instance().print("render", "GPU transparent preparation initialized: bytes=" +
                                                               std::to_string(gpuTransparentSort_->bytes()));
        } catch (const std::exception& error) {
            return fail(error.what());
        }
    }
    if (!gpuTransparentSort_) return false;
    for (std::size_t key = 0; key < transparentTopologies_.size(); ++key) {
        const auto& mesh = sceneMeshes_.at(key);
        if (!gpuTransparentSort_->matchesGeometry(static_cast<unsigned>(key), mesh, transparentTopologies_[key]))
            return fail("Transparent topology requires a source reload");
    }
    try {
        gpuTransparentTickets_[currentFrame_] =
            gpuTransparentSort_->prepare(static_cast<unsigned>(currentFrame_), jointBuffers_[currentFrame_],
                                         gpuTransparentInstances_, cameraPosition_, forward);
        gpuTransparentFallback_.clear();
        return true;
    } catch (const std::exception& error) {
        return fail(error.what());
    }
}

void CharacterSceneRenderer::prepareTransparentIndices() {
    gpuTransparentTickets_[currentFrame_].reset();
    const std::size_t meshCount = sceneMeshes_.size();
    if (!transparentMeshCacheValid_ || transparentPrimitivesByMesh_.size() != meshCount ||
        transparentTopologies_.size() != meshCount) {
        transparentPrimitivesByMesh_.assign(meshCount, {});
        transparentIndexCountByMesh_.assign(meshCount, 0);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = sceneMeshes_.at(key);
            for (const auto& primitive : mesh.primitives)
                if (mesh.materials[primitive.materialIndex].alphaMode == AssetAlphaMode::Blend &&
                    !opaqueSurfaceOverlay(mesh.materials[primitive.materialIndex])) {
                    transparentPrimitivesByMesh_[key].push_back(&primitive);
                    transparentIndexCountByMesh_[key] += primitive.indexCount;
                }
        }
        transparentTopologies_.resize(meshCount);
        for (std::size_t key = 0; key < meshCount; ++key) {
            const auto& mesh = sceneMeshes_.at(key);
            const auto& primitives = transparentPrimitivesByMesh_[key];
            auto& topology = transparentTopologies_[key];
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
        transparentMeshCacheValid_ = true;
    }
    transparentIndexOffsets_.assign(sceneInstances_.size(), 0);
    std::size_t total = 0;
    for (const auto& instance : sceneInstances_) {
        transparentIndexOffsets_[instance.sourceIndex] = total;
        total += transparentIndexCountByMesh_[instance.meshKey];
    }
    transparentDrawsPrepared_ = total != 0;
    if (total == 0) {
        gpuTransparentFallback_ = "no-transparent-work";
        return;
    }
    const Vector3 cameraForward = normalize(subtract(cameraTarget_, cameraPosition_));
    if (prepareGpuTransparentIndices(total, cameraForward)) return;
    // Only the CPU sorter needs host-visible indices. Grow the retired
    // frame slot to the exact demand of every mesh instance, then reuse it.
    oitIndexBuffers_.resize(kMaxFramesInFlight);
    auto& buffer = oitIndexBuffers_.at(currentFrame_);
    if (buffer.size < total * sizeof(std::uint32_t)) {
        allocator_->destroyBuffer(buffer);
        buffer = allocator_->createBuffer(total * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    }
    for (const auto& instance : sceneInstances_) {
        const auto& mesh = sceneMeshes_.at(instance.meshKey);
        const auto& transparentPrimitives = transparentPrimitivesByMesh_[instance.meshKey];
        if (transparentPrimitives.empty()) continue;
        const auto& pose = instancePoses_.at(instance.sourceIndex);
        auto* output =
            static_cast<std::uint32_t*>(buffer.mapped) + transparentIndexOffsets_[instance.sourceIndex];
        writeSortedTransparentIndices(
            transparentTopologies_[instance.meshKey],
            [&](std::uint32_t index) {
                return transformPosition(instance.model,
                                         deformedVertexPosition(mesh, index, pose.pose.get(), pose.morph));
            },
            cameraPosition_, cameraForward, output, transparencyScratch_, preparationWorkers_);
    }
}

void CharacterSceneRenderer::buildSceneState() {
    state_.pickables.resize(sceneInstances_.size());
    for (std::size_t i = 0; i < sceneInstances_.size(); ++i) {
        const auto& instance = sceneInstances_[i];
        const auto* mesh = &sceneMeshes_.at(instance.meshKey);
        const auto* pose =
            instance.sourceIndex < instancePoses_.size() ? &instancePoses_[instance.sourceIndex] : nullptr;
        auto& dst = state_.pickables[i];
        if (dst.node != instance.nodeId) dst.node = instance.nodeId;
        dst.asset = mesh;
        dst.model = instance.model;
        dst.pose = pose ? pose->pose.get() : nullptr;
        dst.morph = pose ? pose->morph : std::array<float, 2>{};
    }
    state_.asset = &sceneMeshes_.front();
    state_.modelMatrix = currentModel_.data();
    state_.selectedPrimitiveIndex = selectedPrimitiveIndex_;
    state_.primitiveCount = sceneMeshes_.front().primitives.size();
}

} // namespace azurerender
