#include "render/scene_passes/StaticDepthIndices.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include "scenes/CharacterSceneRenderer.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#include "resources/BinaryFile.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <cstring>
#include <cmath>
#include "scenes/CharacterRecordingTransform.hpp"
#include "render/PrimitiveOpacity.hpp"
using namespace azurerender::internal;

namespace azurerender {
void CharacterGeometryBindings::use(RenderGraph &graph, RenderGraph::PassId pass,
                                    bool instanceDataNeeded) const {
    for (std::size_t key = 0; key < vertices.size(); ++key) {
        graph.use(pass, vertices[key], RenderGraphUsage::VertexBuffer, false);
        graph.use(pass, indices.at(key), RenderGraphUsage::IndexBuffer, false);
    }
    for (auto resource : {joints, morphTargets, morphWeights})
        graph.use(pass, resource, RenderGraphUsage::VertexStorage, false);
    if (instanceDataNeeded)
        graph.use(pass, instanceData, RenderGraphUsage::VertexStorage, false);
    if (skinned)
        graph.use(pass, *skinned, RenderGraphUsage::VertexStorage, false);
}

void CharacterShadowFeature::declarePasses(RenderGraph &graph, const SceneGraphResources &resources,
                                           const RenderContext &context, RenderGraphBlackboard &board) {
    const auto &geometry = board.require(characterGeometry);
    const auto frozenContext = geometry.context;
    const auto frozenInstances = geometry.instances;
    rhi::RenderPassBeginDesc shadowBegin{};
    shadowBegin.renderPass = context.shadowRenderPass;
    shadowBegin.framebuffer = context.shadowFramebuffer;
    shadowBegin.extent = {context.shadowMapSize, context.shadowMapSize};
    VkClearValue shadowClear{};
    shadowClear.depthStencil = {1.0F, 0};
    shadowBegin.clearValues = {shadowClear};
    const auto previous = graph.resources().at(resources.shadow).previousDepthSubmission;
    const bool hit = renderer_.prepareStaticDraws(context, previous) &&
        graph.retainDepthHistory(resources.shadow, context.shadowImage, previous);
    RenderGraph::PassId shadow;
    if (hit) {
        shadow = graph.addCommandPass("character-shadow", [frozenContext](rhi::ICommandRecorder& commands) {
            if (frozenContext->gpuTimingEnabled)
                commands.writeTimestamp(frozenContext->timestampQueryPool, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        });
        graph.use(shadow, resources.shadow, RenderGraphUsage::Sampled, false);
    } else {
        renderer_.staticDraws_.redrawShadow();
        shadow = graph.addGraphicsPass(
            "character-shadow", shadowBegin,
            [&renderer = renderer_, frozenContext, frozenInstances](rhi::ICommandRecorder &commands) {
                const auto &context = *frozenContext;
                renderer.recordShadowDraws(context, 0, context.shadowCascadeCount,
                                           frozenInstances.get(), &commands);
            },
            [frozenContext](rhi::ICommandRecorder &commands) {
                const auto &context = *frozenContext;
                if (context.gpuTimingEnabled)
                    commands.writeTimestamp(context.timestampQueryPool, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            });
        geometry.use(graph, shadow, true);
        graph.attachment(shadow, resources.shadow, RenderGraphUsage::DepthAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }
    auto *bounds = renderer_.shadowBounds_[context.currentFrame].get();
    rhi::BufferBarrierDesc boundsInitial{};
    boundsInitial.buffer = bounds->buffer().buffer;
    boundsInitial.size = bounds->depthBoundsBytes();
    boundsInitial.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    boundsInitial.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    const auto boundsResource = graph.importBuffer("shadow-tile-bounds", boundsInitial);
    const auto boundsPass = graph.addCommandPass(
        "shadow-tile-bounds",
        [&renderer = renderer_, bounds,
         slot = static_cast<unsigned>(context.currentFrame)](rhi::ICommandRecorder &commands) {
            renderer.recordShadowHistoryReady(commands, slot);
            bounds->record(commands);
        });
    if (hit) graph.dependsOn(boundsPass, shadow);
    graph.use(boundsPass, resources.shadow, RenderGraphUsage::ComputeSampled, false);
    graph.use(boundsPass, boundsResource, RenderGraphUsage::Storage, true);
    std::optional<RenderGraph::ResourceId> objectRecordsResource, objectAtlasResource;
    if (renderer_.objectShadowPrepared_) {
        auto initial = boundsInitial;
        initial.offset = bounds->objectRecordsOffset();
        initial.size = bounds->buffer().size - initial.offset;
        initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
        initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        objectRecordsResource = graph.importBuffer("object-shadow-records-v1", initial);
    }
    if (!frozenInstances->objectShadowPages.empty()) {
        rhi::ImageBarrierDesc initial{};
        initial.image = renderer_.objectShadowAtlas_->image().image;
        initial.newLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        initial.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        objectAtlasResource = graph.importImage("object-shadow-atlas", initial);
        const auto objectPass = graph.addGraphicsPass(
            "object-shadow-atlas", renderer_.objectShadowAtlas_->beginDescription(),
            [&renderer = renderer_, frozenContext, frozenInstances](rhi::ICommandRecorder &commands) {
                renderer.recordObjectShadows(*frozenContext, *frozenInstances, commands);
            });
        geometry.use(graph, objectPass, true);
        graph.attachment(objectPass, *objectAtlasResource, RenderGraphUsage::DepthAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }
    board.publish(characterShadow,
                  CharacterShadowOutputs{boundsResource, objectRecordsResource, objectAtlasResource});
}

void CharacterSceneRenderer::recordObjectShadows(const RenderContext &context,
                                                 const SceneInstanceSnapshot &snapshot,
                                                 rhi::ICommandRecorder &commands) {
    for (const auto &page : snapshot.objectShadowPages)
        recordShadowDraws(context, 4, 1, &snapshot, &commands, &page);
}

void CharacterSceneRenderer::recordShadowPass(const RenderContext &context) {
    rhi::ICommandRecorder &commands = *context.commands;
    rhi::RenderPassBeginDesc shadowPass{};
    shadowPass.renderPass = context.shadowRenderPass;
    shadowPass.framebuffer = context.shadowFramebuffer;
    shadowPass.extent = {context.shadowMapSize, context.shadowMapSize};
    VkClearValue shadowClear{};
    shadowClear.depthStencil = {1.0F, 0};
    shadowPass.clearValues = {shadowClear};
    commands.beginRenderPass(shadowPass);
    recordShadowDraws(context, 0, context.shadowCascadeCount, instanceSnapshot_.get());
    commands.endRenderPass();
    if (context.gpuTimingEnabled) {
        commands.writeTimestamp(context.timestampQueryPool, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    }
}

void CharacterSceneRenderer::recordShadowDraws(const RenderContext &context, std::uint32_t firstCascade,
                                               std::uint32_t cascadeCount,
                                               const SceneInstanceSnapshot *snapshot,
                                               rhi::ICommandRecorder *recordingCommands,
                                               const ObjectShadowPage *objectPage) {
    if (cascadeCount == 0) return;
    if (snapshot == nullptr)
        throw std::logic_error("Shadow recording requires an instance snapshot");
    rhi::ICommandRecorder &commands = recordingCommands != nullptr ? *recordingCommands : *context.commands;

    const std::uint32_t cascadeResolution = objectPage ? kObjectShadowTileSize : context.shadowMapSize / 2;
    VkPipeline boundPipeline = objectPage ? graphics_.view().shadows.object : graphics_.view().shadows.shaded;
    commands.bindPipeline(boundPipeline);
    if (context.submissionCounters != nullptr) {
        ++context.submissionCounters->pipelineBinds;
    }
    if (bindlessTextures_) {
        commands.bindDescriptorSet(graphics_.view().layout, sceneBindings_.sets()[context.currentFrame]);
        if (context.submissionCounters != nullptr) {
            ++context.submissionCounters->descriptorSetBinds;
        }
    }
    for (std::uint32_t cascade = firstCascade; cascade < firstCascade + cascadeCount; ++cascade) {
        const VkOffset2D cascadeOffset{
            static_cast<std::int32_t>((objectPage ? objectPage->page % kObjectShadowColumns : cascade % 2) *
                                      cascadeResolution),
            static_cast<std::int32_t>((objectPage ? objectPage->page / kObjectShadowColumns : cascade / 2) *
                                      cascadeResolution),
        };
        const float resolution = static_cast<float>(cascadeResolution);
        commands.setViewport(resolution, resolution, static_cast<float>(cascadeOffset.x),
                             static_cast<float>(cascadeOffset.y));
        if (objectPage)
            commands.setScissor({cascadeResolution - 2, cascadeResolution - 2},
                                {cascadeOffset.x + 1, cascadeOffset.y + 1});
        else
            commands.setScissor({cascadeResolution, cascadeResolution}, cascadeOffset);
        const std::uint32_t shadowLayer =
            objectPage && objectPage->referenceRaster ? 5 + objectPage->page : cascade;
        commands.pushConstants(graphics_.view().layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               sizeof(MaterialPushConstants) + sizeof(MorphPushConstants), &shadowLayer,
                               sizeof(shadowLayer));
        if (context.submissionCounters != nullptr) {
            ++context.submissionCounters->pushConstantUpdates;
        }
        std::vector<std::array<std::uint32_t, 3>> objectSpans;
        if (objectPage && local_shadows::spot(*objectPage)) {
            for (const auto& instance : snapshot->instances) {
                const auto& bounds = instance.worldBounds;
                if (local_shadows::overlaps(*objectPage,bounds.minimum,bounds.maximum))
                    objectSpans.push_back({instance.meshKey, instance.sourceIndex, 1});
            }
        } else if (objectPage)
            objectSpans.push_back(
                {snapshot->instances.at(objectPage->instanceIndex).meshKey, objectPage->instanceIndex, 1});
        const auto &cascadeSpans = objectPage                          ? objectSpans
                                   : snapshot->shadowViewSpans.empty() ? snapshot->shadowSpans
                                                                       : snapshot->shadowViewSpans.at(cascade);
        for (const std::array<std::uint32_t, 3> &span : cascadeSpans) {
            const std::uint32_t meshKey = span[0];
            const std::uint32_t firstInstance = span[1];
            const std::uint32_t instanceCount = span[2];
            const auto recordShadowPrimitives = [&](const LoadedAsset &mesh, const std::uint32_t textureBase,
                                                    const std::size_t globalMaterialBase) {
                for (const AssetPrimitive &primitive : mesh.primitives) {
                    const AssetMaterial &material = mesh.materials[primitive.materialIndex];
                    if (opaqueSurfaceOverlay(material))
                        continue;
                    const bool explicitCoverage =
                        (material.materialFeatures & MaterialFeatureShadowCoverageMask) != 0;
                    if (material.showcasePlatform > 0.5F ||
                        (!explicitCoverage &&
                         (material.materialClass == AssetMaterialClass::Overlay ||
                          (material.materialFeatures & MaterialFeatureMultiplyComposite)))) {
                        continue;
                    }
                    if (!bindlessTextures_) {
                        const std::size_t descriptorIndex = context.currentFrame * totalMaterialCount() +
                                                            globalMaterialBase + primitive.materialIndex;
                        commands.bindDescriptorSet(graphics_.view().layout, sceneBindings_.sets()[descriptorIndex]);
                        if (context.submissionCounters != nullptr) {
                            ++context.submissionCounters->descriptorSetBinds;
                        }
                    }
                    const MaterialPushConstants materialConstants{
                        material.alphaCutoff,
                        static_cast<std::uint32_t>(material.alphaMode),
                        material.emissiveStrength,
                        material.showcasePlatform,
                        material.aoColor,
                        material.lamShadowColor,
                        material.materialClass == AssetMaterialClass::Hair ? material.hairViewParameters
                                                                           : material.matcapColor,
                        material.hairParameters,
                        material.styleParameters,
                        material.featureParameters,
                        static_cast<std::uint32_t>(material.materialClass),
                        material.materialFeatures,
                        material.materialProfileVersion,
                        static_cast<std::uint32_t>((globalMaterialBase + primitive.materialIndex) << 1U),
                    };
                    commands.pushConstants(graphics_.view().layout,
                                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                           &materialConstants, sizeof(materialConstants));
                    MorphPushConstants morphConstants{};
                    morphConstants.weights = snapshot->settings.morphWeights;
                    morphConstants.gizmoTransform =
                        primitiveGizmoTransform(snapshot->gizmo, &primitive - mesh.primitives.data());
                    if (objectPage) {
                        const auto world =
                            internal::multiply(snapshot->instances.at(firstInstance).model,
                                               morphConstants.gizmoTransform);
                        morphConstants.gizmoTransform =
                            objectPage->referenceRaster ? world
                                                        : internal::multiply(objectPage->worldToClip, world);
                    }
                    if (bindlessTextures_) {
                        morphConstants.textureBaseIndex =
                            textureBase + primitive.materialIndex * kMaterialTextureSlots;
                    }
                    forEachPrimitiveOpacityRun(
                        snapshot->nodeWorldOpacities, primitive.nodeIndex, firstInstance, instanceCount,
                        [&](const PrimitiveOpacityRun &run) {
                            if (run.opacity == 0)
                                return;
                            const VkPipeline pipeline = sampling_.materialUvPipeline(
                                material,
                                fullyCoveredShadow(material, run.opacity)
                                    ? (objectPage ? graphics_.view().shadows.objectDepth : graphics_.view().shadows.depth)
                                : sampling_.needsCoverage() && material.coverageTexture.present
                                    ? (objectPage ? graphics_.view().shadows.objectCoverage : graphics_.view().shadows.coverage)
                                    : (objectPage ? graphics_.view().shadows.object : graphics_.view().shadows.shaded));
                            if (pipeline != boundPipeline) {
                                commands.bindPipeline(pipeline);
                                boundPipeline = pipeline;
                                if (context.submissionCounters)
                                    ++context.submissionCounters->pipelineBinds;
                            }
                            morphConstants.nodeOpacity = run.opacity;
                            commands.pushConstants(
                                graphics_.view().layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                sizeof(MaterialPushConstants), &morphConstants, sizeof(morphConstants));
                            const bool covered = !objectPage && !referenceCamera_ && meshes_ && !meshes_->empty()
                                && pipeline == graphics_.view().shadows.depth;
                            const auto bytes = covered ? meshes_->at(meshKey).indices.size : 0;
                            const auto firstIndex = depth_index::first(mesh, primitive, bytes, covered);
                            commands.drawIndexed(primitive.indexCount, firstIndex, run.instanceCount,
                                                 run.firstInstance);
                            if (context.submissionCounters != nullptr) {
                                ++context.submissionCounters->drawCalls;
                                context.submissionCounters->pushConstantUpdates += 2;
                            }
                        });
                }
            };
            if (meshKey == 0) {
                commands.bindVertexBuffer(snapshot->buffers.vertices.at(meshKey), 0);
                commands.bindIndexBuffer(snapshot->buffers.indices.at(meshKey), 0);
                recordShadowPrimitives(asset_, kSharedTextureSlots, 0);
            } else {
                const AdditionalResource &resource = *additionalResources_[meshKey - 1];
                commands.bindVertexBuffer(snapshot->buffers.vertices.at(meshKey), 0);
                commands.bindIndexBuffer(snapshot->buffers.indices.at(meshKey), 0);
                recordShadowPrimitives(resource.asset, resource.textureBase, resource.globalMaterialBase);
            }
        }
    }
}

void CharacterSceneRenderer::initializeShadowHistory(const RenderContext &context) {
    if (!shadowHistoryCapable_)
        return;
    try {
        shadowHistory_ = std::make_unique<ShadowHistoryCache>(
            *rhi_, context.renderExtent, 2, 1,
            readBinaryFile(shaderDirectory_ + "/shadow_history_clear.comp.spv"));
        // The frame inputs grow only after the corresponding completion fence.
        for (auto &buffer : shadowHistoryInputs_) {
            buffer = allocator_->createBuffer(104, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            std::memset(buffer.mapped, 0, 104);
            allocator_->flush(buffer, 0, 104);
        }
    } catch (const std::exception &error) {
        destroyShadowHistory();
        shadowHistoryCapable_ = false;
        RuntimeDiagnostics::instance().print("render", std::string("Shadow history allocation fallback: ") +
                                                           error.what());
    }
}
void CharacterSceneRenderer::destroyShadowHistory() noexcept {
    cancelShadowHistory();
    shadowHistory_.reset();
    shadowHistoryCasters_.clear();
    shadowHistorySubmittedSlot_.reset();
    shadowHistorySubmission_ = 0;
    if (allocator_)
        for (auto &buffer : shadowHistoryInputs_) {
            allocator_->destroyBuffer(buffer);
            buffer = {};
        }
    shadowHistoryStatisticsValid_ = {};
}
void CharacterSceneRenderer::cancelShadowHistory() noexcept {
    shadowHistoryView_.invalidate();
    shadowHistoryClear_.reset();
    shadowHistoryRecorded_ = false;
}
void CharacterSceneRenderer::prepareShadowHistory() {
    shadowHistoryRecorded_ = false;
    shadowHistoryClear_.reset();
    if (!shadowHistory_)
        return;
    const auto slot = static_cast<unsigned>(currentFrame_);
    auto &buffer = shadowHistoryInputs_.at(slot);
    allocator_->invalidate(buffer, 0, buffer.size);
    const auto *old = static_cast<const std::uint32_t *>(buffer.mapped);
    if (shadowHistoryStatisticsValid_[slot]) {
        shadowHistoryRequests_ += old[20];
        shadowHistoryEligible_ += old[21];
        shadowHistoryHits_ += old[22];
        shadowHistoryStatisticsValid_[slot] = false;
    }
    const auto count = sceneInstances_.size(), bytes = 96 + 8 * std::max<std::size_t>(1, count);
    if (bytes > buffer.size) {
        auto replacement = allocator_->createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        allocator_->destroyBuffer(buffer);
        buffer = replacement;
        SceneDescriptorWriter::updateHistory(*rhi_, sceneBindings_, slot,
            {shadowHistory_->buffer(slot ^ 1U, 0), shadowHistory_->buffer(slot, 0), buffer});
    }
    std::vector<float> identity;
    identity.reserve(256 + count * 17);
    const auto append = [&](const auto &values) {
        identity.insert(identity.end(), values.begin(), values.end());
    };
    append(viewMatrix_);
    append(projectionMatrix_);
    append(samplingProjectionMatrix_);
    for (const auto &matrix : cascadeLightViewProjections_)
        append(matrix);
    const auto *uniform = static_cast<const float *>(uniformBuffers_.at(slot).mapped);
    identity.insert(identity.end(), uniform, uniform + 41 * 4);
    append(gizmoTranslation_);
    append(gizmoRotation_);
    append(gizmoScale_);
    identity.push_back(gizmoActive_ ? 1.F : 0.F);
    identity.push_back(float(selectedPrimitiveIndex_));
    std::array<ShadowHistoryDirtyRect, 4> dirty{};
    std::vector<ShadowHistoryCaster> casters(count);
    std::vector<std::array<std::uint32_t, 2>> ranges(count, {UINT32_MAX, 0});
    ShadowHistoryPrimitiveRanges allocator;
    const VkExtent2D tile{shadowCascadeResolution_, shadowCascadeResolution_};
    const auto dirtyBounds = [&](const scene::AxisAlignedBounds &bounds) {
        for (unsigned cascade = 0; cascade < activeShadowCascades_; ++cascade)
            dirty[cascade].include(shadowHistoryProjectBounds(bounds.minimum, bounds.maximum,
                                                              cascadeLightViewProjections_[cascade], tile));
    };
    for (const auto &instance : sceneInstances_) {
        const auto &mesh =
            instance.meshKey == 0 ? asset_ : additionalResources_.at(instance.meshKey - 1)->asset;
        const auto &pose = instancePoses_.at(instance.sourceIndex);
        const bool animated = std::any_of(animationFrames_.begin(), animationFrames_.end(),
                                          [&](const auto &frame) { return frame.node == instance.nodeId; });
        const bool dynamic = mesh.hasSkin || !mesh.animations.empty() || !mesh.morphRanges.empty() ||
                             animated || pose.morph[0] != 0.F || pose.morph[1] != 0.F ||
                             std::signbit(pose.morph[0]) || std::signbit(pose.morph[1]);
        casters.at(instance.sourceIndex) = {instance.worldBounds, dynamic};
        if (dynamic)
            dirtyBounds(instance.worldBounds);
        else {
            identity.push_back(float(instance.meshKey));
            append(instance.model);
            if (mesh.indices.size() <= UINT32_MAX) {
                const auto indices = static_cast<std::uint32_t>(mesh.indices.size());
                const auto base = allocator.reserve(indices);
                if (base != UINT32_MAX)
                    ranges.at(instance.sourceIndex) = {base, indices};
            }
        }
    }
    for (const auto &previous : shadowHistoryCasters_)
        if (previous.dynamic)
            dirtyBounds(previous.bounds);
    shadowHistoryCasters_ = std::move(casters);
    const bool unchanged = shadowHistoryView_.begin(identity, outlineMaskViewExtent_, temporalSceneGeneration_);
    const bool reuse = unchanged && shadowHistorySubmittedSlot_ && *shadowHistorySubmittedSlot_ == (slot ^ 1U);
    auto *words = static_cast<std::uint32_t *>(buffer.mapped);
    std::memset(words, 0, static_cast<std::size_t>(bytes));
    words[0] = outlineMaskViewExtent_.width;
    words[1] = outlineMaskViewExtent_.height;
    words[2] = reuse ? 1U : 0U;
    words[3] = static_cast<std::uint32_t>(count);
    for (unsigned cascade = 0; cascade < 4; ++cascade) {
        const auto &rect = dirty[cascade];
        const std::array<float, 4> values{float(rect.left), float(rect.top), float(rect.right),
                                          float(rect.bottom)};
        std::memcpy(words + 4 + cascade * 4, values.data(), 16);
    }
    if (count)
        std::memcpy(words + 24, ranges.data(), count * 8);
    allocator_->flush(buffer, 0, bytes);
    shadowHistoryClear_ = shadowHistory_->prepareClear(slot, 0);
}
void CharacterSceneRenderer::recordShadowHistoryReady(rhi::ICommandRecorder &commands, unsigned slot) {
    if (!shadowHistory_ || !shadowHistoryClear_)
        return;
    const auto &previous = shadowHistory_->buffer(slot ^ 1U, 0);
    const auto &inputs = shadowHistoryInputs_.at(slot);
    commands.bufferBarrier({previous.buffer, 0, previous.size, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
                            VK_ACCESS_SHADER_READ_BIT});
    commands.bufferBarrier({inputs.buffer, 0, inputs.size, VK_PIPELINE_STAGE_HOST_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT,
                            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
    shadowHistory_->recordClear(commands, *shadowHistoryClear_);
    shadowHistoryClear_.reset();
    shadowHistoryRecorded_ = true;
}
void CharacterSceneRenderer::commitShadowHistory(std::uint64_t submission) noexcept {
    if (shadowHistory_ && shadowHistoryRecorded_ && submission > shadowHistorySubmission_) {
        shadowHistoryView_.commit();
        shadowHistorySubmittedSlot_ = static_cast<unsigned>(currentFrame_);
        shadowHistorySubmission_ = submission;
        shadowHistoryStatisticsValid_.at(currentFrame_) = true;
    } else
        shadowHistoryView_.invalidate();
    shadowHistoryRecorded_ = false;
    shadowHistoryClear_.reset();
}
void CharacterSceneRenderer::recordShadowHistoryReadback(rhi::ICommandRecorder &commands, unsigned slot) {
    if (!shadowHistory_)
        return;
    const auto &inputs = shadowHistoryInputs_.at(slot);
    commands.bufferBarrier({inputs.buffer, 0, inputs.size, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT});
}
} // namespace azurerender
