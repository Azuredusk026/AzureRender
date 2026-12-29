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
    for (const auto& instance : sceneInstances_) {
        const auto& mesh = sceneMeshes_.at(instance.meshKey);
        joints += mesh.jointMatrices.size() * sizeof(std::array<float, 16>);
        vertices += mesh.vertices.size() * sizeof(GpuSkinnedVertex);
        morphBytes += morphGpuMeshes_.at(instance.meshKey).weightCount * sizeof(float);
    }
    if (morphBytes > kMorphGpuBudgetBytes)
        throw std::runtime_error("Instance morph weights exceed 128 MiB frame budget");
    const std::array<VkDeviceSize, 4> required{joints, vertices, sceneInstances_.size() * sizeof(InstanceGpuData),
                                               morphBytes};
    const std::array<rhi::GpuBuffer*, 4> slots{
        &jointBuffers_[currentFrame_], computeSkinningEnabled_ ? &skinnedVertexBuffers_[currentFrame_] : nullptr,
        &instanceBuffers_[currentFrame_], &morphWeightBuffers_[currentFrame_]};
    std::array<rhi::GpuBuffer, 4> candidates{};
    try {
        for (unsigned i = 0; i < slots.size(); ++i)
            if (slots[i] && required[i] > slots[i]->size) {
                const auto growth = std::max(required[i], slots[i]->size + slots[i]->size / 2);
                const auto bytes = i == 3 ? std::min<VkDeviceSize>(growth, kMorphGpuBudgetBytes) : growth;
                candidates[i] = allocator_->createBuffer(
                    bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | (i == 1 ? VK_BUFFER_USAGE_VERTEX_BUFFER_BIT : 0),
                    i != 1);
            }
    } catch (...) {
        for (auto& candidate : candidates) allocator_->destroyBuffer(candidate);
        throw;
    }
    bool changed = false;
    for (unsigned i = 0; i < slots.size(); ++i)
        if (candidates[i].buffer) {
            allocator_->destroyBuffer(*slots[i]);
            *slots[i] = candidates[i];
            changed = true;
            if (i == 1) staticSkinningOutputs_.at(currentFrame_).invalidate();
        }
    if (!changed) return;
    if (motion_.enabled()) motion_.encoder().invalidateBindings(static_cast<std::uint32_t>(currentFrame_));
    SceneDescriptorWriter::updateGeometry(*rhi_, sceneBindings_, currentFrame_, jointBuffers_[currentFrame_],
                                          instanceBuffers_[currentFrame_], morphWeightBuffers_[currentFrame_],
                                          computeSkinningEnabled_ ? &skinnedVertexBuffers_[currentFrame_]
                                                                  : nullptr);
    if (computeSkinningEnabled_)
        for (std::uint32_t key = 0; key < meshResourceCount(); ++key) {
            const auto set = skinningDescriptorSets_[currentFrame_ * meshResourceCount() + key];
            rhi_->writeDescriptorBuffer({set, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                         jointBuffers_[currentFrame_].buffer, jointBuffers_[currentFrame_].size});
            rhi_->writeDescriptorBuffer({set, 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                         skinnedVertexBuffers_[currentFrame_].buffer,
                                         skinnedVertexBuffers_[currentFrame_].size});
            rhi_->writeDescriptorBuffer({set, 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                         morphWeightBuffers_[currentFrame_].buffer,
                                         morphWeightBuffers_[currentFrame_].size});
        }
}

void CharacterSceneRenderer::prepareInstancePoses(const SceneFrameData& frame) {
    ensureInstanceCapacity();
    auto& poseTrace = RasterPoseTrace::instance();
    const bool recordPose = poseTrace.begin();
    constexpr float kPi = 3.14159265358979323846F;
    instancePoses_.clear();
    instancePoses_.reserve(sceneInstances_.size());
    instanceShadowCascadeMasks_.assign(sceneInstances_.size(), 0);
    bindPoseCachedCopies_ = 0;
    bindPoseSharedInstances_ = 0;
    skinningDispatches_.clear();
    if (computeSkinningEnabled_) {
        auto& cache = staticSkinningOutputs_.at(currentFrame_);
        cache.begin(sceneInstances_.size());
        skinningOutputTicket_ = {static_cast<std::uint32_t>(currentFrame_), cache.generation()};
    }
    std::uint32_t jointBase = 0, vertexBase = 0, morphWeightBase = 0;
    const Matrix4 gizmoMatrix =
        gizmoActive_ ? multiply(translation(gizmoTranslation_[0], gizmoTranslation_[1], gizmoTranslation_[2]),
                                multiply(multiply(rotationX(gizmoRotation_[0] * kPi / 180),
                                                  rotationY(gizmoRotation_[1] * kPi / 180)),
                                         multiply(rotationZ(gizmoRotation_[2] * kPi / 180),
                                                  scale(gizmoScale_[0], gizmoScale_[1], gizmoScale_[2]))))
                     : scale(1, 1, 1);
    std::unordered_map<std::string_view, const NodeAnimationFrame*> animationByNode;
    if (!animationFrames_.empty()) {
        animationByNode.reserve(animationFrames_.size());
        for (const auto& value : animationFrames_) animationByNode.emplace(value.node, &value);
    }
    std::unordered_map<std::string_view, const scene::ParticleEmitter*> emitters;
    for (const auto& node : scene_.nodes)
        if (node.visible && node.renderComponents)
            if (const auto* emitter = node.renderComponents->get<scene::ParticleEmitter>())
                emitters.emplace(node.id, emitter);
    for (auto& instance : sceneInstances_) {
        const auto& mesh = sceneMeshes_.at(instance.meshKey);
        const NodeAnimationFrame* animationPtr = nullptr;
        if (!animationByNode.empty()) {
            const auto foundAnim = animationByNode.find(instance.nodeId);
            if (foundAnim != animationByNode.end()) animationPtr = foundAnim->second;
        }
        AssetPose writablePose;
        std::shared_ptr<const AssetPose> preparedPose;
        auto morph = renderSettings_->morphWeights;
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
            writablePose = *loadedBindPoses_.at(instance.meshKey);
            const scene::ParticleEmitter* parent = nullptr;
            if (!emitter.birthSource.empty()) {
                const auto found = emitters.find(emitter.birthSource);
                if (found != emitters.end()) {
                    const auto source = std::find_if(sceneInstances_.begin(), sceneInstances_.end(),
                        [&](const auto& other) { return other.nodeId == emitter.birthSource; });
                    if (source == sceneInstances_.end() ||
                        sceneMeshes_.at(source->meshKey).jointNodes.size() !=
                            std::size_t(emitter.sourceSlots) * found->second->atlasFrames)
                        throw std::invalid_argument("Particle birth source capacity mismatch");
                    for (unsigned i = 0; i < 16; ++i)
                        if (std::abs(source->model[i] - instance.model[i]) > .0001F)
                            throw std::invalid_argument("Particle birth source requires a common basis");
                    parent = found->second;
                }
            }
            sampleParticlePose(emitter, mesh, writablePose, time, frame.skyDetailTier, instance.model,
                               subtract(cameraPosition_, cameraTarget_),
                               {viewMatrix_[1], viewMatrix_[5], viewMatrix_[9]}, parent);
        } else if (animationPtr != nullptr) {
            writablePose =
                samplePresentedAnimationPose(mesh, *animationPtr, &loadedAnimations_.at(instance.meshKey));
            morph = animationPtr->morph;
        } else if (!mesh.animations.empty()) {
            const auto clip = frame.playback.clipForMesh(instance.meshKey, mesh.animations.size());
            writablePose = sampleAnimationPose(mesh, clip, frame.playback.seconds, true,
                                               &loadedAnimations_.at(instance.meshKey));
        } else {
            if (mesh.morphRanges.empty() || (morph[0] == 0.F && morph[1] == 0.F)) {
                preparedPose = loadedBindPoses_.at(instance.meshKey);
                ++bindPoseSharedInstances_;
            } else {
                writablePose = *loadedBindPoses_.at(instance.meshKey);
                ++bindPoseCachedCopies_;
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
        const std::size_t morphWeightCount = morphGpuMeshes_.at(instance.meshKey).weightCount;
        if (morphWeightCount > 0) {
            const auto weights = flattenMorphGpuWeights(mesh, pose);
            if (!weights.empty())
                std::memcpy(static_cast<float*>(morphWeightBuffers_[currentFrame_].mapped) + morphWeightBase,
                            weights.data(), weights.size() * sizeof(float));
        }
        std::memcpy(static_cast<std::array<float, 16>*>(jointBuffers_[currentFrame_].mapped) + jointBase,
                    pose.jointMatrices.data(), pose.jointMatrices.size() * sizeof(std::array<float, 16>));
        const auto& meshInfo = cachedMeshFrameInfo_.at(instance.meshKey);
        const bool staticBindPose =
            preparedPose == loadedBindPoses_.at(instance.meshKey) && morph == cachedStaticMorphWeights_;
        if (!staticBindPose || gizmoActive_) {
            auto bounds =
                staticBindPose
                    ? meshInfo.staticBounds
                    : expandBounds(
                          jointBounds_.at(instance.meshKey).evaluate(mesh, morph, pose.jointMatrices, &pose),
                          meshInfo.displacementMargin);
            if (gizmoActive_) {
                bounds = includeTransformedBounds(bounds, gizmoMatrix);
            }
            instance.worldBounds = expandBounds(scene::transformBounds(bounds, instance.model),
                                                meshInfo.worldDisplacementMargin);
        }
        if (recordPose) {
            poseTrace.record(instance.nodeId, mesh, pose, instance.model, instance.worldBounds.minimum,
                             instance.worldBounds.maximum, morph, animationPtr);
        }
        instancePoses_.push_back(
            {std::move(preparedPose), instance.meshKey, jointBase, vertexBase, morph, morphWeightBase});
        // Preserve stable pose slices for every instance. Only views that
        // consume deformed geometry require writing the GPU vertex slice.
        const auto& worldBounds = instance.worldBounds;
        const bool requiredByMain =
            scene::boundsInsideFrustum(viewFrustum_, worldBounds.minimum, worldBounds.maximum);
        std::uint8_t cascadeMask = 0;
        for (std::size_t c = 0; c < activeShadowCascades_; ++c) {
            if (scene::boundsInsideFrustum(shadowCascadeFrusta_[c], worldBounds.minimum, worldBounds.maximum))
                cascadeMask |= static_cast<std::uint8_t>(1U << c);
        }
        instanceShadowCascadeMasks_[instance.sourceIndex] = cascadeMask;
        const bool requiredByShadow = cascadeMask != 0;
        const bool consumed =
            !cullingEnabled_ || requiredByMain || requiredByShadow ||
            std::any_of(objectShadowPages_.begin(), objectShadowPages_.end(), [&](const ObjectShadowPage& page) {
                return local_shadows::spot(page)
                           ? local_shadows::overlaps(page, worldBounds.minimum, worldBounds.maximum)
                           : page.instanceIndex == instance.sourceIndex;
            });
        const bool reusable = !mesh.hasSkin && mesh.animations.empty() && mesh.morphRanges.empty() &&
                              animationPtr == nullptr && morph[0] == 0.F && morph[1] == 0.F &&
                              !std::signbit(morph[0]) && !std::signbit(morph[1]);
        const bool produce = computeSkinningEnabled_
                                 ? staticSkinningOutputs_.at(currentFrame_)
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
                static_cast<std::uint32_t>(instancePoses_.back().pose->jointMatrices.size()),
                1,
                morphGpuMeshes_.at(instance.meshKey).tableBase,
                morphWeightBase,
                morphGpuMeshes_.at(instance.meshKey).weightCount};
            if (skinningDispatches_.empty() || skinningDispatches_.back().meshKey != instance.meshKey ||
                !appendSkinningSlice(skinningDispatches_.back().parameters, slice))
                skinningDispatches_.push_back({instance.meshKey, slice});
        }
        jointBase += static_cast<std::uint32_t>(instancePoses_.back().pose->jointMatrices.size());
        vertexBase += static_cast<std::uint32_t>(mesh.vertices.size());
        morphWeightBase += static_cast<std::uint32_t>(morphWeightCount);
    }
    if (jointBase > 0)
        allocator_->flush(jointBuffers_[currentFrame_], 0,
                          std::min<VkDeviceSize>(jointBuffers_[currentFrame_].size,
                                                 VkDeviceSize(jointBase) * sizeof(std::array<float, 16>)));
    if (morphWeightBase > 0)
        allocator_->flush(morphWeightBuffers_[currentFrame_], 0,
                          std::min<VkDeviceSize>(morphWeightBuffers_[currentFrame_].size,
                                                 VkDeviceSize(morphWeightBase) * sizeof(float)));
    if (recordPose) poseTrace.finish();
}

std::array<float, 4> CharacterSceneRenderer::instanceFaceLight(const LoadedAsset& mesh, const AssetPose& pose,
                                                               const Matrix4& model) const {
    const AssetFaceSdfProfile* profile = nullptr;
    if (!faceSdfPrepared_) return {0, 0, -1, 0};
    for (const auto& material : mesh.materials)
        if (material.faceSdf.present) {
            profile = &material.faceSdf;
            break;
        }
    if (!profile || profile->headNode >= pose.nodeWorldMatrices.size()) return {0, 0, -1, 0};
    const auto head = multiply(model, pose.nodeWorldMatrices[profile->headNode]);
    const auto& bind = mesh.nodeWorldMatrices.at(profile->headNode);
    const Vector3 local{dot(frameCharacterLight_, normalize({head[0], head[1], head[2]})),
                        dot(frameCharacterLight_, normalize({head[4], head[5], head[6]})),
                        dot(frameCharacterLight_, normalize({head[8], head[9], head[10]}))};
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
    const std::size_t count = sceneMeshes_.size();
    if (cachedMeshFrameInfo_.size() == count && cachedStaticMorphWeights_ == morphWeights) return;
    cachedMeshFrameInfo_.resize(count);
    cachedStaticMorphWeights_ = morphWeights;
    for (std::size_t meshKey = 0; meshKey < count; ++meshKey) {
        const auto& mesh = sceneMeshes_.at(meshKey);
        auto& info = cachedMeshFrameInfo_[meshKey];
        info.displacementMargin = materialDisplacementMargin(mesh);
        info.worldDisplacementMargin = materialWorldDisplacementMargin(mesh);
        const auto* bindPose = meshKey < loadedBindPoses_.size() ? loadedBindPoses_[meshKey].get() : nullptr;
        const auto& joints = bindPose ? bindPose->jointMatrices : mesh.jointMatrices;
        info.staticBounds = expandBounds(jointBounds_.at(meshKey).evaluate(mesh, morphWeights, joints, bindPose),
                                         info.displacementMargin);
        info.hasFaceSdf = std::any_of(mesh.materials.begin(), mesh.materials.end(),
                                      [](const AssetMaterial& m) { return m.faceSdf.present; });
        info.hasFaceFrame = resolveMaterialFrame(mesh).has_value();
    }
}

void CharacterSceneRenderer::rebuildSceneInstances(const SceneFrameData& frame) {
    ensureCachedMeshFrameInfo(renderSettings_->morphWeights);
    std::vector<scene::AxisAlignedBounds> meshBounds;
    meshBounds.reserve(cachedMeshFrameInfo_.size());
    for (const auto& info : cachedMeshFrameInfo_) meshBounds.push_back(info.staticBounds);
    if (gizmoActive_) {
        constexpr float kPi = 3.14159265358979323846F;
        const Matrix4 gizmo =
            multiply(translation(gizmoTranslation_[0], gizmoTranslation_[1], gizmoTranslation_[2]),
                     multiply(multiply(rotationX(gizmoRotation_[0] * kPi / 180.0F),
                                       rotationY(gizmoRotation_[1] * kPi / 180.0F)),
                              multiply(rotationZ(gizmoRotation_[2] * kPi / 180.0F),
                                       scale(gizmoScale_[0], gizmoScale_[1], gizmoScale_[2]))));
        for (std::size_t meshKey = 0; meshKey < meshBounds.size(); ++meshKey) {
            meshBounds[meshKey] = includeTransformedBounds(meshBounds[meshKey], gizmo);
            meshBounds[meshKey] =
                expandBounds(meshBounds[meshKey], cachedMeshFrameInfo_[meshKey].displacementMargin);
        }
    }
    // Instances come from scene nodes; the QA stress knob clones a
    // single-node scene onto a grid to prove draw counts stay flat as
    // instances grow.
    sceneInstances_.clear();
    if (scene_.nodes.size() == 1 && scene_.nodes.front().visible && qaInstanceCount_ > 1) {
        sceneInstances_.reserve(qaInstanceCount_);
        const std::uint32_t gridSide =
            static_cast<std::uint32_t>(std::ceil(std::sqrt(static_cast<double>(qaInstanceCount_))));
        constexpr float kGridSpacing = 2.2F;
        for (std::uint32_t index = 0; index < qaInstanceCount_; ++index) {
            const float offsetX = static_cast<float>(index % gridSide) * kGridSpacing;
            const float offsetZ = static_cast<float>(index / gridSide) * kGridSpacing;
            scene::SceneInstance instance{};
            instance.model = multiply(translation(offsetX, 0.0F, offsetZ), currentModel_);
            instance.worldBounds = expandBounds(scene::transformBounds(meshBounds.front(), instance.model),
                                                cachedMeshFrameInfo_.front().worldDisplacementMargin);
            instance.sourceIndex = index;
            instance.nodeId = scene_.nodes.front().id;
            instance.meshKey = 0;
            sceneInstances_.push_back(instance);
        }
    } else {
        const auto& nodeWorldTransforms = sceneTransforms_.resolve(scene_);
        bool visMatches = cachedNodeLayoutValid_ && cachedNodeVisibility_.size() == scene_.nodes.size() &&
                          cachedNodeMeshKeys_.size() == scene_.nodes.size();
        for (std::size_t i = 0; visMatches && i < scene_.nodes.size(); ++i)
            visMatches = cachedNodeVisibility_[i] == static_cast<std::uint8_t>(scene_.nodes[i].visible ? 1 : 0);
        if (!visMatches) {
            cachedNodeMeshKeys_.clear();
            cachedNodeMeshKeys_.reserve(scene_.nodes.size());
            cachedNodeVisibility_.resize(scene_.nodes.size());
            for (std::size_t i = 0; i < scene_.nodes.size(); ++i) {
                const auto& node = scene_.nodes[i];
                cachedNodeVisibility_[i] = node.visible ? 1 : 0;
                const auto found =
                    node.visible ? loadedResourceMeshKeys_.find(node.resourceId) : loadedResourceMeshKeys_.end();
                cachedNodeMeshKeys_.push_back(found == loadedResourceMeshKeys_.end() ? meshBounds.size()
                                                                                     : found->second);
            }
            cachedNodeOrder_ = scene::stableMeshNodeOrder(cachedNodeMeshKeys_, meshBounds.size());
            cachedNodeLayoutValid_ = true;
        }
        const auto& nodeMeshKeys = cachedNodeMeshKeys_;
        const auto& nodeOrder = cachedNodeOrder_;
        sceneInstances_.reserve(nodeOrder.size());
        for (const auto nodeIndex : nodeOrder) {
            const auto meshKey = nodeMeshKeys[nodeIndex];
            const scene::SceneNodeDesc& node = scene_.nodes[nodeIndex];
            const scene::AxisAlignedBounds& localBounds = meshBounds.at(meshKey);
            const Matrix4 nodeTransform = nodeIndex < nodeWorldTransforms.size()
                                              ? nodeWorldTransforms[nodeIndex]
                                              : scene::composeTrs(node.translation, node.rotation, node.scale);
            scene::SceneInstance instance{};
            instance.model = meshKey == 0 ? multiply(nodeTransform, currentModel_) : nodeTransform;
            instance.worldBounds = expandBounds(scene::transformBounds(localBounds, instance.model),
                                                cachedMeshFrameInfo_.at(meshKey).worldDisplacementMargin);
            instance.sourceIndex = static_cast<std::uint32_t>(sceneInstances_.size());
            instance.meshKey = static_cast<std::uint32_t>(meshKey);
            instance.nodeId = node.id;
            sceneInstances_.push_back(instance);
        }
    }

    if (referenceCamera_ && !sceneInstances_.empty()) {
        std::array<float, 3> lo = sceneInstances_.front().worldBounds.minimum,
                             hi = sceneInstances_.front().worldBounds.maximum;
        for (const auto& instance : sceneInstances_)
            for (unsigned a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], instance.worldBounds.minimum[a]);
                hi[a] = std::max(hi[a], instance.worldBounds.maximum[a]);
            }
        ReferenceCameraView device;
        device.extent = referenceCamera_->descriptor().extent;
        device.depthConvention = ReferenceDepthConvention::Forward;
        const auto matrix = multiply(projectionMatrix_, viewMatrix_);
        for (unsigned c = 0; c < 4; ++c)
            for (unsigned r = 0; r < 4; ++r) device.projection.parameters.columns[c][r] = matrix[c * 4 + r];
        viewFrustum_ =
            prepareReferenceRasterFrustum(*referenceCamera_, PreparedReferenceCameraView(device), lo, hi, false)
                .planes();
        if (referenceProjectedSurface_ || renderSettings_->outline.silhouetteWidthPixels > 0) {
            viewFrustum_ = {};
            viewFrustum_.conservativeMargin = 0;
            viewFrustum_.referenceWPlane = {0, 0, 0, 0};
        }
    }
    materialOriginInstances_ =
        materialOriginNodes_.empty()
            ? nullptr
            : std::make_shared<const MaterialOriginInstances>(sceneInstances_, materialOriginNodes_);
    if (materialOriginInstances_ && materialOriginInstances_->gpuCount() > instanceCapacity_)
        throw std::length_error("Material origin instances exceed the allocated frame buffer");
    prepareObjectShadows();
    prepareInstancePoses(frame);
    if (gpuCullingEnabled_ && (!singlePassOpaqueActive_ || visibilityPrototype_) && !sceneInstances_.empty()) {
        std::vector<GpuCullBounds> bounds;
        std::vector<VkDrawIndexedIndirectCommand> commands;
        std::vector<GpuSurfaceIdentity> surfaces;
        indirectInstanceOffsets_.clear();
        for (const auto& instance : sceneInstances_) {
            indirectInstanceOffsets_.push_back(commands.size());
            bounds.push_back({{instance.worldBounds.minimum[0], instance.worldBounds.minimum[1],
                               instance.worldBounds.minimum[2], 0},
                              {instance.worldBounds.maximum[0], instance.worldBounds.maximum[1],
                               instance.worldBounds.maximum[2], 0}});
            const auto& mesh = sceneMeshes_.at(instance.meshKey);
            std::uint32_t primitiveIndex = 0;
            const auto materialBase = static_cast<std::uint32_t>(materialTable_.range(instance.meshKey).first);
            for (const auto& primitive : mesh.primitives) {
                commands.push_back({primitive.indexCount, 1, primitive.firstIndex, 0, instance.sourceIndex});
                if (visibilityPrototype_)
                    surfaces.push_back(
                        {instance.sourceIndex, primitiveIndex, materialBase + primitive.materialIndex, 0});
                ++primitiveIndex;
            }
        }
        const auto capacity = std::max(bounds.size(), commands.size());
        if (gpuCullingCapacities_[currentFrame_] < capacity) {
            auto resources = std::make_unique<GpuCullingResources>(*rhi_);
            resources->initialize(azurerender::readBinaryFile(
                                      shaderDirectory_ + (visibilityPrototype_ ? "/visibility_prototype.comp.spv"
                                                                               : "/cull_indirect.comp.spv")),
                                  static_cast<std::uint32_t>(capacity), visibilityPrototype_,
                                  referenceCameraPrepared_);
            gpuCullingFrames_[currentFrame_] = std::move(resources);
            gpuCullingCapacities_[currentFrame_] = capacity;
        }
        if (visibilityPrototype_) {
            VisibilityPrototype::validateSources(bounds, commands, surfaces);
            gpuCullingFrames_[currentFrame_]->upload(bounds, commands, surfaces);
        } else
            gpuCullingFrames_[currentFrame_]->upload(bounds, commands);
    }
    visibleInstances_.clear();
    if (cullingEnabled_) {
        static_cast<void>(scene::appendVisibleInstances(sceneInstances_, viewFrustum_, visibleInstances_));
    } else {
        for (const scene::SceneInstance& entry : sceneInstances_) {
            visibleInstances_.push_back(&entry);
        }
    }

    scene::InstanceSpanBuilder spans(visibleSpansByMeshKey_);
    for (const auto* instance : visibleInstances_) spans.append(*instance);

    if (sceneInstances_.empty() || instanceBuffers_.empty()) {
        return;
    }
    auto* destination = static_cast<InstanceGpuData*>(instanceBuffers_[currentFrame_].mapped);
    const std::size_t instanceCount = sceneInstances_.size();
    const Matrix4 kIdentityFaceFrame = scale(1.0F, 1.0F, 1.0F);
    for (std::size_t slot = 0; slot < instanceCount; ++slot) {
        const Matrix4& model = sceneInstances_[slot].model;
        destination[slot].model = model;
        const std::uint32_t meshKey = sceneInstances_[slot].meshKey;
        const auto& pose = instancePoses_.at(slot);
        const auto& mesh = sceneMeshes_.at(meshKey);
        const auto& meshInfo = cachedMeshFrameInfo_.at(meshKey);
        destination[slot].meta = {pose.jointBase, pose.vertexBase, morphGpuMeshes_.at(meshKey).tableBase,
                                  pose.morphWeightBase};
        destination[slot].faceLight = (faceSdfPrepared_ && meshInfo.hasFaceSdf)
                                          ? instanceFaceLight(mesh, *pose.pose, model)
                                          : std::array<float, 4>{0.0F, 0.0F, -1.0F, 0.0F};
        destination[slot].morph = {pose.morph[0], pose.morph[1]};
        destination[slot].objectShadowIndex = 0;
        destination[slot].instanceFlags = 0;
        destination[slot].faceFrame =
            meshInfo.hasFaceFrame ? instanceFaceFrame(mesh, *pose.pose, model) : kIdentityFaceFrame;
        // The same association as the per-frame uniform path so a single
        // instance reproduces the original values exactly.
        const auto clip = multiply(samplingProjectionMatrix_, multiply(viewMatrix_, model));
        destination[slot].modelViewProjection = clip;
        if (conservativeClipMatrices_.size() < sceneInstances_.size())
            conservativeClipMatrices_.resize(sceneInstances_.size());
        conservativeClipMatrices_[slot] = clip;
        for (std::size_t cascade = 0; cascade < kShadowCascadeCount; ++cascade) {
            destination[slot].cascadeLightModelViewProjection[cascade] =
                multiply(cascadeLightViewProjections_[cascade], model);
        }
    }
    for (std::size_t index = 0; index < objectShadowPages_.size(); ++index)
        if (!local_shadows::spot(objectShadowPages_[index]))
            destination[objectShadowPages_[index].instanceIndex].objectShadowIndex =
                static_cast<std::uint32_t>(index + 1);
    if (materialOriginInstances_)
        for (const auto& copy : materialOriginInstances_->copies()) {
            const auto& instance = sceneInstances_.at(copy.sourceIndex);
            const auto& pose = instancePoses_.at(copy.sourceIndex).pose;
            const auto origin = multiply(instance.model, pose->nodeWorldMatrices.at(copy.node));
            auto& alias = destination[copy.gpuIndex];
            alias = destination[copy.sourceIndex];
            for (unsigned axis = 0; axis < 3; ++axis) alias.faceFrame[12 + axis] = origin[12 + axis];
            alias.instanceFlags |= InstanceGpuData::kMaterialRimOrigin;
        }
    allocator_->flush(instanceBuffers_[currentFrame_], 0, instanceBuffers_[currentFrame_].size);
}

std::uint32_t CharacterSceneRenderer::materialOriginFirstInstance(const AssetMaterial& material,
                                                                  const SceneInstanceSnapshot* snapshot,
                                                                  std::uint32_t first,
                                                                  std::uint32_t count) const {
    const auto origin = materialOriginNode(material);
    if (!origin) return first;
    const auto& plan = snapshot ? snapshot->materialOrigins : materialOriginInstances_;
    if (!plan) throw std::logic_error("Material origin instance plan is unavailable");
    return plan->firstInstance(*origin, first, count);
}

void CharacterSceneRenderer::prepareObjectShadows() {
    std::unordered_map<std::string, const ecs::ObjectShadowComponent*> settings;
    for (const auto& node : scene_.nodes)
        if (node.objectShadow && node.objectShadow->enabled) settings.emplace(node.id, &*node.objectShadow);
    std::vector<ObjectShadowInput> inputs;
    for (const auto& instance : sceneInstances_) {
        const auto found = settings.find(instance.nodeId);
        if (found != settings.end()) inputs.push_back({*found->second, instance.model, instance.sourceIndex});
    }
    if (!inputs.empty() && !objectShadowPrepared_)
        throw std::runtime_error(
            "Object shadow layout is unavailable; reload the scene with a supported resource profile");
    objectShadowPages_ = buildObjectShadowFrame(inputs, internal::scaleVector(frameCharacterLight_, -1.F)).pages;
    // An enabled shadow component on a light-only node opts this spot into the
    // same frame-owned atlas. Resolve after clustering, including light budget cuts.
    if (!settings.empty() && !sceneInstances_.empty()) {
        std::unordered_map<std::uint64_t, const ecs::ObjectShadowComponent*> spots;
        for (const auto& source : scene_.lights) {
            if (!source.enabled || source.shape.type != LightKind::Spot || !settings.count(source.nodeId))
                continue;
            const auto node = std::find_if(scene_.nodes.begin(), scene_.nodes.end(),
                                           [&](const auto& item) { return item.id == source.nodeId; });
            if (node != scene_.nodes.end() && node->resourceId.empty())
                spots.emplace(stableSceneLightId(source.id), settings.at(source.nodeId));
        }
        if (!spots.empty()) {
            if (!objectShadowPrepared_ || SceneReferenceDepthPass::active(referenceCamera_).objects)
                throw std::runtime_error("Spotlight shadows require an available scene object atlas");
            const auto& lights = frameLights_.lights();
            for (std::size_t i = 0; i < lights.size(); ++i) {
                const auto found = spots.find(lights[i].stableId);
                if (found == spots.end()) continue;
                auto& gpu = packedLights_.at(i);
                local_shadows::append(objectShadowPages_, lights[i], *found->second, gpu);
                std::memcpy(static_cast<char*>(lightBuffers_[currentFrame_].mapped) + i * sizeof(gpu), &gpu,
                            sizeof(gpu));
            }
        }
    }
    if (!objectShadowPrepared_) return;
    const bool materialVisibility = SceneReferenceDepthPass::active(referenceCamera_).objects;
    auto& bound = referenceMaterialVisibilityBound_[currentFrame_];
    if (bound != materialVisibility) {
        const auto slot = static_cast<unsigned>(currentFrame_);
        SceneDescriptorWriter::updateVisibility(
            *rhi_, sceneBindings_, slot,
            {materialVisibility ? referencePass_.objectView(slot) : materialTable_.fallback().view,
             materialVisibility ? referencePass_.targets().objectIdView(slot) : referenceObjectIdFallbackView_},
            materialVisibility, bound);
    }
    if (SceneReferenceDepthPass::active(referenceCamera_).objects && !objectShadowPages_.empty()) {
        SceneReferenceObjectShadowRasterArray raster{};
        bool active = false;
        for (auto& page : objectShadowPages_) {
            if (const auto parameters = sceneReferenceObjectShadowRaster(*referenceCamera_, page)) {
                raster[page.page] = *parameters;
                page.referenceRaster = true;
                active = true;
            }
        }
        if (active) {
            auto& uniform = uniformBuffers_[currentFrame_];
            constexpr auto offset = sizeof(UniformBufferObject);
            if (uniform.size < offset + sizeof(raster))
                throw std::logic_error("Reference object raster uniforms were not prepared");
            std::memcpy(static_cast<char*>(uniform.mapped) + offset, raster.data(), sizeof(raster));
            allocator_->flush(uniform, offset, sizeof(raster));
        }
    }
    objectShadowAtlas_->prepare(objectShadowMaxDimension_, objectShadowPages_, materialVisibility);
    shadowBounds_[currentFrame_]->writeObjectPages(objectShadowPages_);
    const auto view = objectShadowAtlas_->view() ? objectShadowAtlas_->view() : shadowImageView_;
    auto& atlas = objectShadowBoundViews_[currentFrame_];
    if (atlas != view) SceneDescriptorWriter::updateAtlas(*rhi_, sceneBindings_, currentFrame_, view, atlas);
    objectShadowAtlas_->collect(objectShadowBoundViews_);
}

} // namespace azurerender
