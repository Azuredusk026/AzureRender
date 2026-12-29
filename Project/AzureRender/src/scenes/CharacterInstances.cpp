#include "scenes/CharacterSceneRenderer.hpp"
#include "animation/ExpressionPose.hpp"
#include "animation/PresentedPose.hpp"
#include "assets/AssetDeformation.hpp"
#include "assets/MaterialFrame.hpp"
#include "assets/MaterialOrigin.hpp"
#include "assets/MaterialSurfaceProfile.hpp"
#include "render/RenderMath.hpp"
#include "render/SceneReferenceObjectVisibility.hpp"
#include "render/SkinnedVertex.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include "resources/BinaryFile.hpp"
#include "scene/ParticlePose.hpp"
#include "scene/SceneNodeGrouping.hpp"
#include "scene/RenderComponentSet.hpp"
#include "scene/RenderBatching.hpp"
#include "scenes/CharacterRecordingTransform.hpp"
#include "scenes/RasterPoseTrace.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace azurerender {
using namespace internal;

void CharacterSceneRenderer::ensureInstanceCapacity() {
    // The host has retired this frame slot's fence before updateFrame.
    // Grow only its storage; the other slots keep their in-flight buffers.
    VkDeviceSize joints = 0, vertices = 0, morphBytes = 0;
    for (const auto& instance : skin_.sceneInstances) {
        const auto& mesh = inventory_.meshes.at(instance.meshKey);
        joints += mesh.jointMatrices.size() * sizeof(std::array<float, 16>);
        vertices += mesh.vertices.size() * sizeof(GpuSkinnedVertex);
        morphBytes += skin_.morphGpuMeshes.at(instance.meshKey).weightCount * sizeof(float);
    }
    if (morphBytes > kMorphGpuBudgetBytes)
        throw std::runtime_error("Instance morph weights exceed 128 MiB frame budget");
    const std::array<VkDeviceSize, 4> required{joints, vertices, skin_.sceneInstances.size() * sizeof(mesh::InstanceGpuData),
                                               morphBytes};
    const std::array<rhi::GpuBuffer*, 4> slots{
        &skin_.jointBuffers[view_.currentFrame], bindings_.computeSkinningEnabled ? &skin_.skinnedVertexBuffers[view_.currentFrame] : nullptr,
        &skin_.instanceBuffers[view_.currentFrame], &skin_.morphWeightBuffers[view_.currentFrame]};
    std::array<rhi::GpuBuffer, 4> candidates{};
    try {
        for (unsigned i = 0; i < slots.size(); ++i)
            if (slots[i] && required[i] > slots[i]->size) {
                const auto growth = std::max(required[i], slots[i]->size + slots[i]->size / 2);
                const auto bytes = i == 3 ? std::min<VkDeviceSize>(growth, kMorphGpuBudgetBytes) : growth;
                candidates[i] = device_.allocator->createBuffer(
                    bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | (i == 1 ? VK_BUFFER_USAGE_VERTEX_BUFFER_BIT : 0),
                    i != 1);
            }
    } catch (...) {
        for (auto& candidate : candidates) device_.allocator->destroyBuffer(candidate);
        throw;
    }
    bool changed = false;
    for (unsigned i = 0; i < slots.size(); ++i)
        if (candidates[i].buffer) {
            device_.allocator->destroyBuffer(*slots[i]);
            *slots[i] = candidates[i];
            changed = true;
            if (i == 1) skin_.staticSkinningOutputs.at(view_.currentFrame).invalidate();
        }
    if (!changed) return;
    if (reflection_.motion.enabled()) reflection_.motion.encoder().invalidateBindings(static_cast<std::uint32_t>(view_.currentFrame));
    SceneDescriptorWriter::updateGeometry(*device_.rhi, bindings_.descriptors, view_.currentFrame, skin_.jointBuffers[view_.currentFrame],
                                          skin_.instanceBuffers[view_.currentFrame], skin_.morphWeightBuffers[view_.currentFrame],
                                          bindings_.computeSkinningEnabled ? &skin_.skinnedVertexBuffers[view_.currentFrame]
                                                                  : nullptr);
    if (bindings_.computeSkinningEnabled)
        for (std::uint32_t key = 0; key < inventory_.meshResourceCount(); ++key) {
            const auto set = skin_.descriptorSets[view_.currentFrame * inventory_.meshResourceCount() + key];
            device_.rhi->writeDescriptorBuffer({set, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                         skin_.jointBuffers[view_.currentFrame].buffer, skin_.jointBuffers[view_.currentFrame].size});
            device_.rhi->writeDescriptorBuffer({set, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                         skin_.skinnedVertexBuffers[view_.currentFrame].buffer,
                                         skin_.skinnedVertexBuffers[view_.currentFrame].size});
            device_.rhi->writeDescriptorBuffer({set, 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                         skin_.morphWeightBuffers[view_.currentFrame].buffer,
                                         skin_.morphWeightBuffers[view_.currentFrame].size});
        }
}

void CharacterSceneRenderer::prepareInstancePoses(const SceneFrameData& frame) {
    ensureInstanceCapacity();
    auto& poseTrace = RasterPoseTrace::instance();
    const bool recordPose = poseTrace.begin();
    constexpr float kPi = 3.14159265358979323846F;
    skin_.instancePoses.clear();
    skin_.instancePoses.reserve(skin_.sceneInstances.size());
    shadows_.instanceShadowCascadeMasks.assign(skin_.sceneInstances.size(), 0);
    skin_.bindPoseCachedCopies = 0;
    skin_.bindPoseSharedInstances = 0;
    skin_.dispatches.clear();
    if (bindings_.computeSkinningEnabled) {
        auto& cache = skin_.staticSkinningOutputs.at(view_.currentFrame);
        cache.begin(skin_.sceneInstances.size());
        skin_.outputTicket = {static_cast<std::uint32_t>(view_.currentFrame), cache.generation()};
    }
    std::uint32_t jointBase = 0, vertexBase = 0, morphWeightBase = 0;
    const Matrix4 gizmoMatrix =
        view_.gizmoActive ? multiply(translation(view_.gizmoTranslation[0], view_.gizmoTranslation[1], view_.gizmoTranslation[2]),
                                multiply(multiply(rotationX(view_.gizmoRotation[0] * kPi / 180),
                                                  rotationY(view_.gizmoRotation[1] * kPi / 180)),
                                         multiply(rotationZ(view_.gizmoRotation[2] * kPi / 180),
                                                  scale(view_.gizmoScale[0], view_.gizmoScale[1], view_.gizmoScale[2]))))
                     : scale(1, 1, 1);
    std::unordered_map<std::string_view, const NodeAnimationFrame*> animationByNode;
    if (!skin_.animationFrames.empty()) {
        animationByNode.reserve(skin_.animationFrames.size());
        for (const auto& value : skin_.animationFrames) animationByNode.emplace(value.node, &value);
    }
    std::unordered_map<std::string_view, const scene::ParticleEmitter*> emitters;
    for (const auto& node : view_.scene.nodes)
        if (node.visible && node.renderComponents)
            if (const auto* emitter = node.renderComponents->get<scene::ParticleEmitter>())
                emitters.emplace(node.id, emitter);
    for (auto& instance : skin_.sceneInstances) {
        const auto& mesh = inventory_.meshes.at(instance.meshKey);
        const NodeAnimationFrame* animationPtr = nullptr;
        if (!animationByNode.empty()) {
            const auto foundAnim = animationByNode.find(instance.nodeId);
            if (foundAnim != animationByNode.end()) animationPtr = foundAnim->second;
        }
        AssetPose writablePose;
        std::shared_ptr<const AssetPose> preparedPose;
        auto morph = view_.settings->morphWeights;
        const auto particle = emitters.empty() ? emitters.end() : emitters.find(instance.nodeId);
        if (particle != emitters.end()) {
            const auto& emitter = *particle->second;
            double time = frame.simulationPresentationSeconds.value_or(frame.timeSeconds);
            if (!emitter.clockNode.empty()) {
                const auto clock = animationByNode.find(emitter.clockNode);
                // Hide until the shared graph has published its first sample.
                time = clock == animationByNode.end() ? -1. : clock->second->samples.empty()
                    ? clock->second->time : clock->second->samples.front().time;
            }
            writablePose = *inventory_.loadedBindPoses.at(instance.meshKey);
            const scene::ParticleEmitter* parent = nullptr;
            if (!emitter.birthSource.empty()) {
                const auto found = emitters.find(emitter.birthSource);
                if (found != emitters.end()) {
                    const auto source = std::find_if(skin_.sceneInstances.begin(), skin_.sceneInstances.end(),
                        [&](const auto& other) { return other.nodeId == emitter.birthSource; });
                    if (source == skin_.sceneInstances.end() ||
                        inventory_.meshes.at(source->meshKey).jointNodes.size() !=
                            std::size_t(emitter.sourceSlots) * found->second->atlasFrames)
                        throw std::invalid_argument("Particle birth source capacity mismatch");
                    for (unsigned i = 0; i < 16; ++i)
                        if (std::abs(source->model[i] - instance.model[i]) > .0001F)
                            throw std::invalid_argument("Particle birth source requires a common basis");
                    parent = found->second;
                }
            }
            sampleParticlePose(emitter, mesh, writablePose, time, frame.skyDetailTier, instance.model,
                               subtract(view_.cameraPosition, view_.cameraTarget),
                               {view_.viewMatrix[1], view_.viewMatrix[5], view_.viewMatrix[9]}, parent);
        } else if (animationPtr != nullptr) {
            writablePose =
                samplePresentedAnimationPose(mesh, *animationPtr, &inventory_.loadedAnimations.at(instance.meshKey));
            morph = animationPtr->morph;
        } else if (!mesh.animations.empty()) {
            const auto clip = frame.playback.clipForMesh(instance.meshKey, mesh.animations.size());
            writablePose = sampleAnimationPose(mesh, clip, frame.playback.seconds, true,
                                               &inventory_.loadedAnimations.at(instance.meshKey));
        } else {
            if (mesh.morphRanges.empty() || (morph[0] == 0.F && morph[1] == 0.F)) {
                preparedPose = inventory_.loadedBindPoses.at(instance.meshKey);
                ++skin_.bindPoseSharedInstances;
            } else {
                writablePose = *inventory_.loadedBindPoses.at(instance.meshKey);
                ++skin_.bindPoseCachedCopies;
            }
        }
        if (!preparedPose) {
            if (animationPtr != nullptr && animationPtr->expression)
                writablePose = applyExpressionPose(mesh, writablePose, *animationPtr->expression,
                                                   animationPtr->expressionWeight);
            if (!mesh.morphRanges.empty()) {
                for (auto& values : writablePose.morphWeights)
                    for (unsigned index = 0; index < std::min<std::size_t>(2, values.size()); ++index)
                        if (morph[index] != 0) values[index] = morph[index];
                if (animationPtr != nullptr)
                    applyMorphOverrides(mesh, writablePose, animationPtr->morphOverrides);
            }
            preparedPose = std::make_shared<const AssetPose>(std::move(writablePose));
        }
        const auto& pose = *preparedPose;
        const std::size_t morphWeightCount = skin_.morphGpuMeshes.at(instance.meshKey).weightCount;
        if (morphWeightCount > 0) {
            const auto weights = flattenMorphGpuWeights(mesh, pose);
            if (!weights.empty())
                std::memcpy(static_cast<float*>(skin_.morphWeightBuffers[view_.currentFrame].mapped) + morphWeightBase,
                            weights.data(), weights.size() * sizeof(float));
        }
        std::memcpy(static_cast<std::array<float, 16>*>(skin_.jointBuffers[view_.currentFrame].mapped) + jointBase,
                    pose.jointMatrices.data(), pose.jointMatrices.size() * sizeof(std::array<float, 16>));
        const auto& meshInfo = skin_.cachedMeshFrameInfo.at(instance.meshKey);
        const bool staticBindPose =
            preparedPose == inventory_.loadedBindPoses.at(instance.meshKey) && morph == skin_.cachedStaticMorphWeights;
        if (!staticBindPose || view_.gizmoActive) {
            auto bounds =
                staticBindPose
                    ? meshInfo.staticBounds
                    : expandBounds(
                          inventory_.jointBounds.at(instance.meshKey).evaluate(mesh, morph, pose.jointMatrices, &pose),
                          meshInfo.displacementMargin);
            if (view_.gizmoActive) {
                bounds = includeTransformedBounds(bounds, gizmoMatrix);
            }
            instance.worldBounds = expandBounds(scene::transformBounds(bounds, instance.model),
                                                meshInfo.worldDisplacementMargin);
        }
        if (recordPose) {
            poseTrace.record(instance.nodeId, mesh, pose, instance.model, instance.worldBounds.minimum,
                             instance.worldBounds.maximum, morph, animationPtr);
        }
        skin_.instancePoses.push_back(
            {std::move(preparedPose), instance.meshKey, jointBase, vertexBase, morph, morphWeightBase});
        // Preserve stable pose slices for every instance. Only views that
        // consume deformed geometry require writing the GPU vertex slice.
        const auto& worldBounds = instance.worldBounds;
        const bool requiredByMain =
            scene::boundsInsideFrustum(skin_.viewFrustum, worldBounds.minimum, worldBounds.maximum);
        std::uint8_t cascadeMask = 0;
        for (std::size_t c = 0; c < shadows_.activeShadowCascades; ++c) {
            if (scene::boundsInsideFrustum(shadows_.cascadeFrusta[c], worldBounds.minimum, worldBounds.maximum))
                cascadeMask |= static_cast<std::uint8_t>(1U << c);
        }
        shadows_.instanceShadowCascadeMasks[instance.sourceIndex] = cascadeMask;
        const bool requiredByShadow = cascadeMask != 0;
        const bool consumed =
            !skin_.cullingEnabled || requiredByMain || requiredByShadow ||
            std::any_of(shadows_.objectShadowPages.begin(), shadows_.objectShadowPages.end(), [&](const ObjectShadowPage& page) {
                return local_shadows::spot(page)
                           ? local_shadows::overlaps(page, worldBounds.minimum, worldBounds.maximum)
                           : page.instanceIndex == instance.sourceIndex;
            });
        const bool reusable = !mesh.hasSkin && mesh.animations.empty() && mesh.morphRanges.empty() &&
                              animationPtr == nullptr && morph[0] == 0.F && morph[1] == 0.F &&
                              !std::signbit(morph[0]) && !std::signbit(morph[1]);
        const bool produce = bindings_.computeSkinningEnabled
                                 ? skin_.staticSkinningOutputs.at(view_.currentFrame)
                                       .prepareRange(instance.sourceIndex,
                                                     {instance.meshKey, vertexBase,
                                                      static_cast<std::uint32_t>(mesh.vertices.size())},
                                                     reusable, consumed)
                                 : consumed;
        if (produce) {
            const SkinningBatch slice{
                static_cast<std::uint32_t>(mesh.vertices.size()),
                jointBase,
                morph,
                vertexBase,
                static_cast<std::uint32_t>(skin_.instancePoses.back().pose->jointMatrices.size()),
                1,
                skin_.morphGpuMeshes.at(instance.meshKey).tableBase,
                morphWeightBase,
                skin_.morphGpuMeshes.at(instance.meshKey).weightCount};
            if (skin_.dispatches.empty() || skin_.dispatches.back().meshKey != instance.meshKey ||
                !appendSkinningSlice(skin_.dispatches.back().parameters, slice))
                skin_.dispatches.push_back({instance.meshKey, slice});
        }
        jointBase += static_cast<std::uint32_t>(skin_.instancePoses.back().pose->jointMatrices.size());
        vertexBase += static_cast<std::uint32_t>(mesh.vertices.size());
        morphWeightBase += static_cast<std::uint32_t>(morphWeightCount);
    }
    if (jointBase > 0)
        device_.allocator->flush(skin_.jointBuffers[view_.currentFrame], 0,
                          std::min<VkDeviceSize>(skin_.jointBuffers[view_.currentFrame].size,
                                                 VkDeviceSize(jointBase) * sizeof(std::array<float, 16>)));
    if (morphWeightBase > 0)
        device_.allocator->flush(skin_.morphWeightBuffers[view_.currentFrame], 0,
                          std::min<VkDeviceSize>(skin_.morphWeightBuffers[view_.currentFrame].size,
                                                 VkDeviceSize(morphWeightBase) * sizeof(float)));
    if (recordPose) poseTrace.finish();
}

std::array<float, 4> CharacterSceneRenderer::instanceFaceLight(const LoadedAsset& mesh, const AssetPose& pose,
                                                               const Matrix4& model) const {
    const AssetFaceSdfProfile* profile = nullptr;
    if (!inventory_.faceSdfPrepared) return {0, 0, -1, 0};
    for (const auto& material : mesh.materials)
        if (material.faceSdf.present) {
            profile = &material.faceSdf;
            break;
        }
    if (!profile || profile->headNode >= pose.nodeWorldMatrices.size()) return {0, 0, -1, 0};
    const auto head = multiply(model, pose.nodeWorldMatrices[profile->headNode]);
    const auto& bind = mesh.nodeWorldMatrices.at(profile->headNode);
    const Vector3 local{dot(view_.frameCharacterLight, normalize({head[0], head[1], head[2]})),
                        dot(view_.frameCharacterLight, normalize({head[4], head[5], head[6]})),
                        dot(view_.frameCharacterLight, normalize({head[8], head[9], head[10]}))};
    const auto x = normalize({bind[0], bind[1], bind[2]});
    const auto y = normalize({bind[4], bind[5], bind[6]});
    const auto z = normalize({bind[8], bind[9], bind[10]});
    const auto light = normalize({x[0] * local[0] + y[0] * local[1] + z[0] * local[2],
                                  x[1] * local[0] + y[1] * local[1] + z[1] * local[2],
                                  x[2] * local[0] + y[2] * local[1] + z[2] * local[2]});
    return {light[0], light[1], light[2], 1};
}

Matrix4 CharacterSceneRenderer::instanceFaceFrame(const LoadedAsset& mesh, const AssetPose& pose,
                                                  const Matrix4& model) const {
    Matrix4 result = scale(1, 1, 1);
    if (const auto frame = resolveMaterialFrame(mesh)) {
        const auto& profile = *frame;
        const auto head = multiply(model, pose.nodeWorldMatrices.at(profile.node));
        Matrix4 basis = scale(1, 1, 1);
        for (unsigned a = 0; a < 3; ++a)
            for (unsigned c = 0; c < 3; ++c) basis[a * 4 + c] = profile.basis[a * 3 + c];
        result = multiply(head, basis);
        for (unsigned a = 0; a < 3; ++a) {
            const auto axis = normalize({result[a * 4], result[a * 4 + 1], result[a * 4 + 2]});
            for (unsigned c = 0; c < 3; ++c) result[a * 4 + c] = axis[c];
        }
        return result;
    }
    return result;
}

void CharacterSceneRenderer::ensureCachedMeshFrameInfo(const std::array<float, 2>& morphWeights) {
    const std::size_t count = inventory_.meshes.size();
    if (skin_.cachedMeshFrameInfo.size() == count && skin_.cachedStaticMorphWeights == morphWeights) return;
    skin_.cachedMeshFrameInfo.resize(count);
    skin_.cachedStaticMorphWeights = morphWeights;
    for (std::size_t meshKey = 0; meshKey < count; ++meshKey) {
        const auto& mesh = inventory_.meshes.at(meshKey);
        auto& info = skin_.cachedMeshFrameInfo[meshKey];
        info.displacementMargin = materialDisplacementMargin(mesh);
        info.worldDisplacementMargin = materialWorldDisplacementMargin(mesh);
        const auto* bindPose = meshKey < inventory_.loadedBindPoses.size() ? inventory_.loadedBindPoses[meshKey].get() : nullptr;
        const auto& joints = bindPose ? bindPose->jointMatrices : mesh.jointMatrices;
        info.staticBounds = expandBounds(inventory_.jointBounds.at(meshKey).evaluate(mesh, morphWeights, joints, bindPose),
                                         info.displacementMargin);
        info.hasFaceSdf = std::any_of(mesh.materials.begin(), mesh.materials.end(),
                                      [](const AssetMaterial& m) { return m.faceSdf.present; });
        info.hasFaceFrame = resolveMaterialFrame(mesh).has_value();
    }
}

void CharacterSceneRenderer::rebuildSceneInstances(const SceneFrameData& frame) {
    ensureCachedMeshFrameInfo(view_.settings->morphWeights);
    std::vector<scene::AxisAlignedBounds> meshBounds;
    meshBounds.reserve(skin_.cachedMeshFrameInfo.size());
    for (const auto& info : skin_.cachedMeshFrameInfo) meshBounds.push_back(info.staticBounds);
    if (view_.gizmoActive) {
        constexpr float kPi = 3.14159265358979323846F;
        const Matrix4 gizmo =
            multiply(translation(view_.gizmoTranslation[0], view_.gizmoTranslation[1], view_.gizmoTranslation[2]),
                     multiply(multiply(rotationX(view_.gizmoRotation[0] * kPi / 180.0F),
                                       rotationY(view_.gizmoRotation[1] * kPi / 180.0F)),
                              multiply(rotationZ(view_.gizmoRotation[2] * kPi / 180.0F),
                                       scale(view_.gizmoScale[0], view_.gizmoScale[1], view_.gizmoScale[2]))));
        for (std::size_t meshKey = 0; meshKey < meshBounds.size(); ++meshKey) {
            meshBounds[meshKey] = includeTransformedBounds(meshBounds[meshKey], gizmo);
            meshBounds[meshKey] =
                expandBounds(meshBounds[meshKey], skin_.cachedMeshFrameInfo[meshKey].displacementMargin);
        }
    }
    // Instances come from scene nodes; the QA stress knob clones a
    // single-node scene onto a grid to prove draw counts stay flat as
    // instances grow.
    skin_.sceneInstances.clear();
    if (view_.scene.nodes.size() == 1 && view_.scene.nodes.front().visible && skin_.qaInstanceCount > 1) {
        skin_.sceneInstances.reserve(skin_.qaInstanceCount);
        const std::uint32_t gridSide =
            static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(skin_.qaInstanceCount))));
        constexpr float kGridSpacing = 2.2F;
        for (std::uint32_t index = 0; index < skin_.qaInstanceCount; ++index) {
            const float offsetX = static_cast<float>(index % gridSide) * kGridSpacing;
            const float offsetZ = static_cast<float>(index / gridSide) * kGridSpacing;
            scene::SceneInstance instance{};
            instance.model = multiply(translation(offsetX, 0.0F, offsetZ), view_.currentModel);
            instance.worldBounds = expandBounds(scene::transformBounds(meshBounds.front(), instance.model),
                                                skin_.cachedMeshFrameInfo.front().worldDisplacementMargin);
            instance.sourceIndex = index;
            instance.nodeId = view_.scene.nodes.front().id;
            instance.meshKey = 0;
            skin_.sceneInstances.push_back(instance);
        }
    } else {
        const auto& nodeWorldTransforms = view_.transforms.resolve(view_.scene);
        bool visMatches = skin_.cachedNodeLayoutValid && skin_.cachedNodeVisibility.size() == view_.scene.nodes.size() &&
                          skin_.cachedNodeMeshKeys.size() == view_.scene.nodes.size();
        for (std::size_t i = 0; visMatches && i < view_.scene.nodes.size(); ++i)
            visMatches = skin_.cachedNodeVisibility[i] == static_cast<std::uint8_t>(view_.scene.nodes[i].visible ? 1 : 0);
        if (!visMatches) {
            skin_.cachedNodeMeshKeys.clear();
            skin_.cachedNodeMeshKeys.reserve(view_.scene.nodes.size());
            skin_.cachedNodeVisibility.resize(view_.scene.nodes.size());
            for (std::size_t i = 0; i < view_.scene.nodes.size(); ++i) {
                const auto& node = view_.scene.nodes[i];
                skin_.cachedNodeVisibility[i] = node.visible ? 1 : 0;
                const auto found =
                    node.visible ? inventory_.loadedResourceMeshKeys.find(node.resourceId) : inventory_.loadedResourceMeshKeys.end();
                skin_.cachedNodeMeshKeys.push_back(found == inventory_.loadedResourceMeshKeys.end() ? meshBounds.size()
                                                                                     : found->second);
            }
            skin_.cachedNodeOrder = scene::stableMeshNodeOrder(skin_.cachedNodeMeshKeys, meshBounds.size());
            skin_.cachedNodeLayoutValid = true;
        }
        const auto& nodeMeshKeys = skin_.cachedNodeMeshKeys;
        const auto& nodeOrder = skin_.cachedNodeOrder;
        skin_.sceneInstances.reserve(nodeOrder.size());
        for (const auto nodeIndex : nodeOrder) {
            const auto meshKey = nodeMeshKeys[nodeIndex];
            const scene::SceneNodeDesc& node = view_.scene.nodes[nodeIndex];
            const scene::AxisAlignedBounds& localBounds = meshBounds.at(meshKey);
            const Matrix4 nodeTransform = nodeIndex < nodeWorldTransforms.size()
                                              ? nodeWorldTransforms[nodeIndex]
                                              : scene::composeTrs(node.translation, node.rotation, node.scale);
            scene::SceneInstance instance{};
            instance.model = meshKey == 0 ? multiply(nodeTransform, view_.currentModel) : nodeTransform;
            instance.worldBounds = expandBounds(scene::transformBounds(localBounds, instance.model),
                                                skin_.cachedMeshFrameInfo.at(meshKey).worldDisplacementMargin);
            instance.sourceIndex = static_cast<std::uint32_t>(skin_.sceneInstances.size());
            instance.meshKey = static_cast<std::uint32_t>(meshKey);
            instance.nodeId = node.id;
            skin_.sceneInstances.push_back(instance);
        }
    }

    if (surface_.referenceCamera && !skin_.sceneInstances.empty()) {
        std::array<float, 3> lo = skin_.sceneInstances.front().worldBounds.minimum,
                             hi = skin_.sceneInstances.front().worldBounds.maximum;
        for (const auto& instance : skin_.sceneInstances)
            for (unsigned a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], instance.worldBounds.minimum[a]);
                hi[a] = std::max(hi[a], instance.worldBounds.maximum[a]);
            }
        ReferenceCameraView device;
        device.extent = surface_.referenceCamera->descriptor().extent;
        device.depthConvention = ReferenceDepthConvention::Forward;
        const auto matrix = multiply(view_.projectionMatrix, view_.viewMatrix);
        for (unsigned c = 0; c < 4; ++c)
            for (unsigned r = 0; r < 4; ++r) device.projection.parameters.columns[c][r] = matrix[c * 4 + r];
        skin_.viewFrustum =
            prepareReferenceRasterFrustum(*surface_.referenceCamera, PreparedReferenceCameraView(device), lo, hi, false)
                .planes();
        if (surface_.referenceProjectedSurface || view_.settings->outline.silhouetteWidthPixels > 0) {
            skin_.viewFrustum = {};
            skin_.viewFrustum.conservativeMargin = 0;
            skin_.viewFrustum.referenceWPlane = {0, 0, 0, 0};
        }
    }
    surface_.materialOriginInstances =
        surface_.materialOriginNodes.empty()
            ? nullptr
            : std::make_shared<const MaterialOriginInstances>(skin_.sceneInstances, surface_.materialOriginNodes);
    if (surface_.materialOriginInstances && surface_.materialOriginInstances->gpuCount() > skin_.instanceCapacity)
        throw std::length_error("Material origin instances exceed the allocated frame buffer");
    prepareObjectShadows();
    prepareInstancePoses(frame);
    if (skin_.gpuCullingEnabled && (!surface_.singlePassOpaqueActive || skin_.visibilityPrototype) && !skin_.sceneInstances.empty()) {
        std::vector<GpuCullBounds> bounds;
        std::vector<VkDrawIndexedIndirectCommand> commands;
        std::vector<GpuSurfaceIdentity> surfaces;
        skin_.indirectInstanceOffsets.clear();
        for (const auto& instance : skin_.sceneInstances) {
            skin_.indirectInstanceOffsets.push_back(commands.size());
            bounds.push_back({{instance.worldBounds.minimum[0], instance.worldBounds.minimum[1],
                               instance.worldBounds.minimum[2], 0},
                              {instance.worldBounds.maximum[0], instance.worldBounds.maximum[1],
                               instance.worldBounds.maximum[2], 0}});
            const auto& mesh = inventory_.meshes.at(instance.meshKey);
            std::uint32_t primitiveIndex = 0;
            const auto materialBase = static_cast<std::uint32_t>(inventory_.materials.range(instance.meshKey).first);
            for (const auto& primitive : mesh.primitives) {
                commands.push_back({primitive.indexCount, 1, primitive.firstIndex, 0, instance.sourceIndex});
                if (skin_.visibilityPrototype)
                    surfaces.push_back(
                        {instance.sourceIndex, primitiveIndex, materialBase + primitive.materialIndex, 0});
                ++primitiveIndex;
            }
        }
        const auto capacity = std::max(bounds.size(), commands.size());
        if (skin_.gpuCullingCapacities[view_.currentFrame] < capacity) {
            auto resources = std::make_unique<GpuCullingResources>(*device_.rhi);
            resources->initialize(azurerender::readBinaryFile(
                                      bindings_.shaderDirectory + (skin_.visibilityPrototype ? "/visibility_prototype.comp.spv"
                                                                               : "/cull_indirect.comp.spv")),
                                  static_cast<std::uint32_t>(capacity), skin_.visibilityPrototype,
                                  surface_.referenceCameraPrepared);
            skin_.gpuCullingFrames[view_.currentFrame] = std::move(resources);
            skin_.gpuCullingCapacities[view_.currentFrame] = capacity;
        }
        if (skin_.visibilityPrototype) {
            VisibilityPrototype::validateSources(bounds, commands, surfaces);
            skin_.gpuCullingFrames[view_.currentFrame]->upload(bounds, commands, surfaces);
        } else
            skin_.gpuCullingFrames[view_.currentFrame]->upload(bounds, commands);
    }
    skin_.visibleInstances.clear();
    if (skin_.cullingEnabled) {
        static_cast<void>(scene::appendVisibleInstances(skin_.sceneInstances, skin_.viewFrustum, skin_.visibleInstances));
    } else {
        for (const scene::SceneInstance& entry : skin_.sceneInstances) {
            skin_.visibleInstances.push_back(&entry);
        }
    }

    scene::InstanceSpanBuilder spans(skin_.visibleSpansByMeshKey);
    for (const auto* instance : skin_.visibleInstances) spans.append(*instance);

    if (skin_.sceneInstances.empty() || skin_.instanceBuffers.empty()) {
        return;
    }
    auto* destination = static_cast<mesh::InstanceGpuData*>(skin_.instanceBuffers[view_.currentFrame].mapped);
    const std::size_t instanceCount = skin_.sceneInstances.size();
    const Matrix4 kIdentityFaceFrame = scale(1.0F, 1.0F, 1.0F);
    for (std::size_t slot = 0; slot < instanceCount; ++slot) {
        const Matrix4& model = skin_.sceneInstances[slot].model;
        destination[slot].model = model;
        const std::uint32_t meshKey = skin_.sceneInstances[slot].meshKey;
        const auto& pose = skin_.instancePoses.at(slot);
        const auto& mesh = inventory_.meshes.at(meshKey);
        const auto& meshInfo = skin_.cachedMeshFrameInfo.at(meshKey);
        destination[slot].meta = {pose.jointBase, pose.vertexBase, skin_.morphGpuMeshes.at(meshKey).tableBase,
                                  pose.morphWeightBase};
        destination[slot].faceLight = (inventory_.faceSdfPrepared && meshInfo.hasFaceSdf)
                                          ? instanceFaceLight(mesh, *pose.pose, model)
                                          : std::array<float, 4>{0.0F, 0.0F, -1.0F, 0.0F};
        destination[slot].morph = {pose.morph[0], pose.morph[1]};
        destination[slot].objectShadowIndex = 0;
        destination[slot].instanceFlags = 0;
        destination[slot].faceFrame =
            meshInfo.hasFaceFrame ? instanceFaceFrame(mesh, *pose.pose, model) : kIdentityFaceFrame;
        // The same association as the per-frame uniform path so a single
        // instance reproduces the original values exactly.
        const auto clip = multiply(view_.samplingProjectionMatrix, multiply(view_.viewMatrix, model));
        destination[slot].modelViewProjection = clip;
        if (skin_.conservativeClipMatrices.size() < skin_.sceneInstances.size())
            skin_.conservativeClipMatrices.resize(skin_.sceneInstances.size());
        skin_.conservativeClipMatrices[slot] = clip;
        for (std::size_t cascade = 0; cascade < mesh::kShadowCascadeCount; ++cascade) {
            destination[slot].cascadeLightModelViewProjection[cascade] =
                multiply(shadows_.cascadeLightViewProjections[cascade], model);
        }
    }
    for (std::size_t index = 0; index < shadows_.objectShadowPages.size(); ++index)
        if (!local_shadows::spot(shadows_.objectShadowPages[index]))
            destination[shadows_.objectShadowPages[index].instanceIndex].objectShadowIndex =
                static_cast<std::uint32_t>(index + 1);
    if (surface_.materialOriginInstances)
        for (const auto& copy : surface_.materialOriginInstances->copies()) {
            const auto& instance = skin_.sceneInstances.at(copy.sourceIndex);
            const auto& pose = skin_.instancePoses.at(copy.sourceIndex).pose;
            const auto origin = multiply(instance.model, pose->nodeWorldMatrices.at(copy.node));
            auto& alias = destination[copy.gpuIndex];
            alias = destination[copy.sourceIndex];
            for (unsigned axis = 0; axis < 3; ++axis) alias.faceFrame[12 + axis] = origin[12 + axis];
            alias.instanceFlags |= mesh::InstanceGpuData::kMaterialRimOrigin;
        }
    device_.allocator->flush(skin_.instanceBuffers[view_.currentFrame], 0, skin_.instanceBuffers[view_.currentFrame].size);
}

std::uint32_t CharacterSceneRenderer::materialOriginFirstInstance(const AssetMaterial& material,
                                                                  const SceneInstanceSnapshot* snapshot,
                                                                  std::uint32_t first,
                                                                  std::uint32_t count) const {
    const auto origin = materialOriginNode(material);
    if (!origin) return first;
    const auto& plan = snapshot ? snapshot->materialOrigins : surface_.materialOriginInstances;
    if (!plan) throw std::logic_error("Material origin instance plan is unavailable");
    return plan->firstInstance(*origin, first, count);
}

void CharacterSceneRenderer::prepareObjectShadows() {
    std::unordered_map<std::string, const ecs::ObjectShadowComponent*> settings;
    for (const auto& node : view_.scene.nodes)
        if (node.objectShadow && node.objectShadow->enabled) settings.emplace(node.id, &*node.objectShadow);
    std::vector<ObjectShadowInput> inputs;
    for (const auto& instance : skin_.sceneInstances) {
        const auto found = settings.find(instance.nodeId);
        if (found != settings.end()) inputs.push_back({*found->second, instance.model, instance.sourceIndex});
    }
    if (!inputs.empty() && !shadows_.objectShadowPrepared)
        throw std::runtime_error(
            "Object shadow layout is unavailable; reload the scene with a supported resource profile");
    shadows_.objectShadowPages = buildObjectShadowFrame(inputs, internal::scaleVector(view_.frameCharacterLight, -1.F)).pages;
    // An enabled shadow component on a light-only node opts this spot into the
    // same frame-owned atlas. Resolve after clustering, including light budget cuts.
    if (!settings.empty() && !skin_.sceneInstances.empty()) {
        std::unordered_map<std::uint64_t, const ecs::ObjectShadowComponent*> spots;
        for (const auto& source : view_.scene.lights) {
            if (!source.enabled || source.shape.type != LightKind::Spot || !settings.count(source.nodeId))
                continue;
            const auto node = std::find_if(view_.scene.nodes.begin(), view_.scene.nodes.end(),
                                           [&](const auto& item) { return item.id == source.nodeId; });
            if (node != view_.scene.nodes.end() && node->resourceId.empty())
                spots.emplace(stableSceneLightId(source.id), settings.at(source.nodeId));
        }
        if (!spots.empty()) {
            if (!shadows_.objectShadowPrepared || SceneReferenceDepthPass::active(surface_.referenceCamera).objects)
                throw std::runtime_error("Spotlight shadows require an available scene object atlas");
            const auto& lights = lighting_.frameLights.lights();
            for (std::size_t i = 0; i < lights.size(); ++i) {
                const auto found = spots.find(lights[i].stableId);
                if (found == spots.end()) continue;
                auto& gpu = lighting_.packedLights.at(i);
                local_shadows::append(shadows_.objectShadowPages, lights[i], *found->second, gpu);
                std::memcpy(static_cast<char*>(lighting_.lightBuffers[view_.currentFrame].mapped) + i * sizeof(gpu), &gpu,
                            sizeof(gpu));
            }
        }
    }
    if (!shadows_.objectShadowPrepared) return;
    const bool materialVisibility = SceneReferenceDepthPass::active(surface_.referenceCamera).objects;
    auto& bound = surface_.visibilityBound[view_.currentFrame];
    if (bound != materialVisibility) {
        const auto slot = static_cast<unsigned>(view_.currentFrame);
        SceneDescriptorWriter::updateVisibility(
            *device_.rhi, bindings_.descriptors, slot,
            {materialVisibility ? surface_.referencePass.objectView(slot) : inventory_.materials.fallback().view,
             materialVisibility ? surface_.referencePass.targets().objectIdView(slot) : surface_.referenceObjectIdFallbackView},
            materialVisibility, bound);
    }
    if (SceneReferenceDepthPass::active(surface_.referenceCamera).objects && !shadows_.objectShadowPages.empty()) {
        SceneReferenceObjectShadowRasterArray raster{};
        bool active = false;
        for (auto& page : shadows_.objectShadowPages) {
            if (const auto parameters = sceneReferenceObjectShadowRaster(*surface_.referenceCamera, page)) {
                raster[page.page] = *parameters;
                page.referenceRaster = true;
                active = true;
            }
        }
        if (active) {
            auto& uniform = bindings_.uniformBuffers[view_.currentFrame];
            constexpr auto offset = sizeof(mesh::UniformBufferObject);
            if (uniform.size < offset + sizeof(raster))
                throw std::logic_error("Reference object raster uniforms were not prepared");
            std::memcpy(static_cast<char*>(uniform.mapped) + offset, raster.data(), sizeof(raster));
            device_.allocator->flush(uniform, offset, sizeof(raster));
        }
    }
    shadows_.objectAtlas->prepare(shadows_.objectShadowMaxDimension, shadows_.objectShadowPages, materialVisibility);
    shadows_.bounds[view_.currentFrame]->writeObjectPages(shadows_.objectShadowPages);
    const auto view = shadows_.objectAtlas->view() ? shadows_.objectAtlas->view() : shadows_.imageView;
    auto& atlas = shadows_.objectShadowBoundViews[view_.currentFrame];
    if (atlas != view) SceneDescriptorWriter::updateAtlas(*device_.rhi, bindings_.descriptors, view_.currentFrame, view, atlas);
    shadows_.objectAtlas->collect(shadows_.objectShadowBoundViews);
}

} // namespace azurerender
