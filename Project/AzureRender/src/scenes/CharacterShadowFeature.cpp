#include "render/scene_passes/StaticDepthIndices.hpp"
#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include "scenes/mesh/ShadowFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshLighting.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/GeometryResources.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "render/scene_passes/SceneMaterialFrame.hpp"
#include <algorithm>
#include "render/SceneReferenceObjectVisibility.hpp"
#include "render/RenderMath.hpp"
#include "render/local_shadows/SpotShadow.hpp"
#include "render/features/VolumeLighting.hpp"
#include "resources/BinaryFile.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <cstring>
#include <cmath>
#include "scenes/CharacterRecordingTransform.hpp"
#include "render/PrimitiveOpacity.hpp"
using namespace azurerender::internal;

namespace azurerender {
namespace {
#if defined(AZURE_BATCHED_SHADOW_BOUNDS)
static constexpr unsigned kShadowBoundsTilesPerGroup = 8;
#else
static constexpr unsigned kShadowBoundsTilesPerGroup = 1;
#endif
} // namespace

void ShadowFeature::attach(const RenderContext& context) {
    extent_ = context.renderExtent;
    initializeShadowHistory(context);
    if (shadows_.objectShadowPrepared) {
        shadows_.objectAtlas = std::make_unique<ObjectShadowAtlas>(*device_.rhi, context.compactObjectShadows);
        shadows_.objectAtlas->initialize();
    }
    const auto file = kShadowBoundsTilesPerGroup == 8 ? "/shadow_bounds_batch.comp.spv" : "/shadow_bounds.comp.spv";
    const auto code = readBinaryFile(bindings_.shaderDirectory + file);
    for (auto& bounds : shadows_.bounds) {
        bounds = std::make_unique<ShadowTileBounds>(*device_.rhi);
        bounds->initialize(code, shadows_.imageView, shadows_.sampler, context.shadowMapSize,
                           shadows_.objectShadowPrepared ? kObjectShadowCapacity : 0, kShadowBoundsTilesPerGroup);
    }
}
void ShadowFeature::resize(const RenderContext& context) {
    destroyShadowHistory();
    extent_ = context.renderExtent;
    initializeShadowHistory(context);
}
void ShadowFeature::detach(const RenderContext&) noexcept {
    destroyShadowHistory();
    for (auto& bounds : shadows_.bounds)
        bounds.reset();
    shadows_.objectAtlas.reset();
    shadows_.objectShadowPages.clear();
    shadows_.objectShadowPrepared = false;
    shadows_.objectShadowBoundViews.fill(VK_NULL_HANDLE);
}

void ShadowFeature::declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                                  const RenderContext& context, RenderGraphBlackboard& board) {
    const auto& geometry = board.require(characterGeometry);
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
    const bool hit = board.require(reuseShadowDepth) &&
                     graph.retainDepthHistory(resources.shadow, context.shadowImage, previous);
    RenderGraph::PassId shadow;
    if (hit) {
        shadow = graph.addCommandPass("character-shadow", [frozenContext](rhi::ICommandRecorder& commands) {
            if (frozenContext->gpuTimingEnabled)
                commands.writeTimestamp(frozenContext->timestampQueryPool, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
        });
        graph.use(shadow, resources.shadow, RenderGraphUsage::Sampled, false);
    } else {
        surface_.staticDraws.redrawShadow();
        shadow = graph.addGraphicsPass(
            "character-shadow", shadowBegin,
            [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
                const auto& context = *frozenContext;
                recordShadowDraws(context, 0, context.shadowCascadeCount, frozenInstances.get(), &commands);
            },
            [frozenContext](rhi::ICommandRecorder& commands) {
                const auto& context = *frozenContext;
                if (context.gpuTimingEnabled)
                    commands.writeTimestamp(context.timestampQueryPool, 1, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            });
        geometry.use(graph, shadow, true);
        graph.attachment(shadow, resources.shadow, RenderGraphUsage::DepthAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }
    auto* bounds = shadows_.bounds[context.currentFrame].get();
    rhi::BufferBarrierDesc boundsInitial{};
    boundsInitial.buffer = bounds->buffer().buffer;
    boundsInitial.size = bounds->depthBoundsBytes();
    boundsInitial.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    boundsInitial.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    std::optional<RenderGraph::ResourceId> boundsResource;
    auto shadowReady = shadow;
    if (mainShadowNeedsTileBounds(frozenInstances->settings.shadow.resolve(shadows_.filter))) {
        boundsResource = graph.importBuffer("shadow-tile-bounds", boundsInitial);
        shadowReady = graph.addCommandPass(
            "shadow-tile-bounds",
            [this, bounds, slot = static_cast<unsigned>(context.currentFrame)](rhi::ICommandRecorder& commands) {
                recordShadowHistoryReady(commands, slot);
                bounds->record(commands);
            });
        if (hit) graph.dependsOn(shadowReady, shadow);
        graph.use(shadowReady, resources.shadow, RenderGraphUsage::ComputeSampled, false);
        graph.use(shadowReady, *boundsResource, RenderGraphUsage::Storage, true);
    } else if (shadows_.history) {
        // A fixed kernel still needs history initialization before the first material pass.
        shadowReady = graph.addCommandPass(
            "shadow-history-prepare",
            [this, slot = static_cast<unsigned>(context.currentFrame)](rhi::ICommandRecorder& commands) {
                recordShadowHistoryReady(commands, slot);
            });
        graph.dependsOn(shadowReady, shadow);
    }
    std::optional<RenderGraph::ResourceId> objectRecordsResource, objectAtlasResource;
    if (shadows_.objectShadowPrepared) {
        auto initial = boundsInitial;
        initial.offset = bounds->objectRecordsOffset();
        initial.size = bounds->buffer().size - initial.offset;
        initial.dstStageMask = VK_PIPELINE_STAGE_HOST_BIT;
        initial.dstAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        objectRecordsResource = graph.importBuffer("object-shadow-records-v1", initial);
    }
    if (!frozenInstances->objectShadowPages.empty()) {
        rhi::ImageBarrierDesc initial{};
        initial.image = shadows_.objectAtlas->image().image;
        initial.newLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        initial.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        objectAtlasResource = graph.importImage("object-shadow-atlas", initial);
        const auto objectPass =
            graph.addGraphicsPass("object-shadow-atlas", shadows_.objectAtlas->beginDescription(),
                                  [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
                                      recordObjectShadows(*frozenContext, *frozenInstances, commands);
                                  });
        geometry.use(graph, objectPass, true);
        graph.attachment(objectPass, *objectAtlasResource, RenderGraphUsage::DepthAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }
    CharacterShadowOutputs outputs{boundsResource, objectRecordsResource, objectAtlasResource, shadowReady, {}};
    if (shadows_.history) {
        const auto& inputs = shadows_.historyInputs.at(context.currentFrame);
        outputs.historyReadback = rhi::BufferBarrierDesc{inputs.buffer, 0, inputs.size,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT};
    }
    board.publish(characterShadow, std::move(outputs));
    if (board.find(requestVolumeLighting) && view_.settings->sceneLightingEnabled) {
        VolumeLighting lighting;
        const auto& lights = lighting_.frameLights.lights();
        for (std::size_t i = 0; i < lights.size(); ++i) {
            const auto& source = lights[i];
            if (source.shape.type == LightKind::Directional && source.rasterShadowCaster &&
                context.shadowImageView && shadows_.activeShadowCascades) {
                lighting.sun = VolumeLighting::Sun{
                    {resources.shadow, context.shadowImageView, {context.shadowMapSize, context.shadowMapSize, 1}},
                    scaleVector(source.shape.direction, -1.F),
                    shadows_.cascadeLightViewProjections,
                    shadows_.cascadeSplits};
            }
            if (source.shape.type != LightKind::Spot || source.intensity <= 0.F ||
                (lighting.spot && lighting.spot->atlas))
                continue;
            const auto& gpu = lighting_.packedLights.at(i);
            // The high bits index the submitted record array, independently
            // of compact atlas allocation and the authored tile number.
            const auto record = static_cast<unsigned>(gpu.boxParameters[3]) >> 2u;
            if (!record && lighting.spot) continue;
            auto& spot = lighting.spot.emplace();
            std::copy_n(gpu.positionRadius, 4, spot.positionRadius.begin());
            std::copy_n(gpu.directionOuter, 4, spot.directionOuter.begin());
            std::copy_n(gpu.colorIntensity, 4, spot.colorIntensity.begin());
            std::copy_n(gpu.coneType, 4, spot.cone.begin());
            spot.box = gpu.boxRows;
            spot.boxParameters = gpu.boxParameters;
            if (objectAtlasResource && record && record <= frozenInstances->objectShadowPages.size()) {
                const auto& page = frozenInstances->objectShadowPages[record - 1];
                if (!local_shadows::spot(page)) continue;
                const auto& atlas = *shadows_.objectAtlas;
                spot.atlas = FeatureImageBinding{
                    *objectAtlasResource, atlas.view(), {atlas.image().width, atlas.image().height, 1}};
                spot.worldToUnit = page.gpu.worldToUnitShadow;
                spot.tile = page.gpu.atlasRect;
                spot.bias = page.gpu.biasAndFilter[1];
            }
        }
        board.publish(volumeLighting, std::move(lighting));
    }
}

void ShadowFeature::recordObjectShadows(const RenderContext& context, const SceneInstanceSnapshot& snapshot,
                                        rhi::ICommandRecorder& commands) {
    for (const auto& page : snapshot.objectShadowPages)
        recordShadowDraws(context, 4, 1, &snapshot, &commands, &page);
}

void ShadowFeature::recordShadowDraws(const RenderContext& context, std::uint32_t firstCascade,
                                      std::uint32_t cascadeCount, const SceneInstanceSnapshot* snapshot,
                                      rhi::ICommandRecorder* recordingCommands,
                                      const ObjectShadowPage* objectPage) {
    if (cascadeCount == 0) return;
    if (snapshot == nullptr) throw std::logic_error("Shadow recording requires an instance snapshot");
    rhi::ICommandRecorder& commands = recordingCommands != nullptr ? *recordingCommands : *context.commands;

    const std::uint32_t cascadeResolution = objectPage ? kObjectShadowTileSize : context.shadowMapSize / 2;
    VkPipeline boundPipeline =
        objectPage ? bindings_.graphics.view().shadows.object : bindings_.graphics.view().shadows.shaded;
    commands.bindPipeline(boundPipeline);
    if (context.submissionCounters != nullptr) {
        ++context.submissionCounters->pipelineBinds;
    }
    if (bindings_.bindlessTextures) {
        bindings_.bind(commands, context.currentFrame);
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
        commands.pushConstants(
            bindings_.graphics.view().layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            sizeof(MaterialPushConstants) + sizeof(mesh::MorphPushConstants), &shadowLayer, sizeof(shadowLayer));
        if (context.submissionCounters != nullptr) {
            ++context.submissionCounters->pushConstantUpdates;
        }
        std::vector<scene::InstanceSpan> objectSpans;
        if (objectPage && local_shadows::spot(*objectPage)) {
            for (const auto& instance : snapshot->instances) {
                const auto& bounds = instance.worldBounds;
                if (local_shadows::overlaps(*objectPage, bounds.minimum, bounds.maximum))
                    objectSpans.push_back({instance.meshKey, instance.sourceIndex, 1});
            }
        } else if (objectPage)
            objectSpans.push_back(
                {snapshot->instances.at(objectPage->instanceIndex).meshKey, objectPage->instanceIndex, 1});
        const auto& cascadeSpans = objectPage ? objectSpans : snapshot->shadowViewSpans.at(cascade);
        for (const auto& span : cascadeSpans) {
            const auto meshKey = span.meshKey;
            const auto firstInstance = span.firstInstance;
            const auto instanceCount = span.instanceCount;
            const auto recordShadowPrimitives = [&](const LoadedAsset& mesh, const std::uint32_t textureBase,
                                                    const std::size_t globalMaterialBase) {
                for (const AssetPrimitive& primitive : mesh.primitives) {
                    if (!primitive.castsShadows) continue;
                    const AssetMaterial& material = mesh.materials[primitive.materialIndex];
                    if (opaqueSurfaceOverlay(material)) continue;
                    const bool explicitCoverage =
                        (material.materialFeatures & MaterialFeatureShadowCoverageMask) != 0;
                    if (material.showcasePlatform > 0.5F ||
                        (!explicitCoverage && (material.materialClass == AssetMaterialClass::Overlay ||
                                               (material.materialFeatures & MaterialFeatureMultiplyComposite)))) {
                        continue;
                    }
                    if (!bindings_.bindlessTextures) {
                        bindings_.bind(commands, context.currentFrame, globalMaterialBase + primitive.materialIndex);
                        if (context.submissionCounters != nullptr) {
                            ++context.submissionCounters->descriptorSetBinds;
                        }
                    }
                    const MaterialPushConstants materialConstants(material,
                                                                  globalMaterialBase + primitive.materialIndex);
                    commands.pushConstants(bindings_.graphics.view().layout,
                                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                           &materialConstants, sizeof(materialConstants));
                    mesh::MorphPushConstants morphConstants{};
                    morphConstants.weights = snapshot->settings.morphWeights;
                    morphConstants.gizmoTransform =
                        primitiveGizmoTransform(snapshot->gizmo, &primitive - mesh.primitives.data());
                    if (objectPage) {
                        const auto world = internal::multiply(snapshot->instances.at(firstInstance).model,
                                                              morphConstants.gizmoTransform);
                        morphConstants.gizmoTransform = objectPage->referenceRaster
                                                            ? world
                                                            : internal::multiply(objectPage->worldToClip, world);
                    }
                    if (bindings_.bindlessTextures) {
                        morphConstants.textureBaseIndex =
                            textureBase + primitive.materialIndex * mesh::kMaterialTextureSlots;
                    }
                    forEachPrimitiveOpacityRun(
                        snapshot->nodeWorldOpacities, primitive.nodeIndex, firstInstance, instanceCount,
                        [&](const PrimitiveOpacityRun& run) {
                            if (run.opacity == 0) return;
                            const VkPipeline pipeline = bindings_.sampling.materialUvPipeline(
                                material, fullyCoveredShadow(material, run.opacity)
                                              ? (objectPage ? bindings_.graphics.view().shadows.objectDepth
                                                            : bindings_.graphics.view().shadows.depth)
                                          : bindings_.sampling.needsCoverage() && material.coverageTexture.present
                                              ? (objectPage ? bindings_.graphics.view().shadows.objectCoverage
                                                            : bindings_.graphics.view().shadows.coverage)
                                              : (objectPage ? bindings_.graphics.view().shadows.object
                                                            : bindings_.graphics.view().shadows.shaded));
                            if (pipeline != boundPipeline) {
                                commands.bindPipeline(pipeline);
                                boundPipeline = pipeline;
                                if (context.submissionCounters) ++context.submissionCounters->pipelineBinds;
                            }
                            morphConstants.nodeOpacity = run.opacity;
                            commands.pushConstants(bindings_.graphics.view().layout,
                                                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                                   sizeof(MaterialPushConstants), &morphConstants,
                                                   sizeof(morphConstants));
                            const bool covered = !objectPage && !surface_.referenceCamera && inventory_.gpu &&
                                                 !inventory_.gpu->empty() &&
                                                 pipeline == bindings_.graphics.view().shadows.depth;
                            const auto bytes = covered ? inventory_.gpu->at(meshKey).indices.size : 0;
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
            const auto& range = inventory_.materials.range(meshKey);
            commands.bindVertexBuffer(snapshot->buffers.vertices.at(meshKey), 0);
            commands.bindIndexBuffer(snapshot->buffers.indices.at(meshKey), 0);
            recordShadowPrimitives(inventory_.meshes.at(meshKey), range.textureBase, range.first);
        }
    }
}

void ShadowFeature::initializeShadowHistory(const RenderContext& context) {
    if (!shadows_.historyCapable) return;
    try {
        shadows_.history = std::make_unique<ShadowHistoryCache>(
            *device_.rhi, context.renderExtent, 2, 1,
            readBinaryFile(bindings_.shaderDirectory + "/shadow_history_clear.comp.spv"));
        // The frame inputs grow only after the corresponding completion fence.
        for (auto& buffer : shadows_.historyInputs) {
            buffer = device_.allocator->createBuffer(104, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
            std::memset(buffer.mapped, 0, 104);
            device_.allocator->flush(buffer, 0, 104);
        }
    } catch (const std::exception& error) {
        destroyShadowHistory();
        shadows_.historyCapable = false;
        RuntimeDiagnostics::instance().print("render",
                                             std::string("Shadow history allocation fallback: ") + error.what());
    }
}
void ShadowFeature::destroyShadowHistory() noexcept {
    onFrameAbandoned();
    shadows_.history.reset();
    shadows_.historyCasters.clear();
    shadows_.historySubmittedSlot.reset();
    shadows_.historySubmission = 0;
    if (device_.allocator)
        for (auto& buffer : shadows_.historyInputs) {
            device_.allocator->destroyBuffer(buffer);
            buffer = {};
        }
    shadows_.historyStatisticsValid = {};
}
void ShadowFeature::onFrameAbandoned() noexcept {
    shadows_.historyView.invalidate();
    shadows_.historyClear.reset();
    shadows_.historyRecorded = false;
}
void ShadowFeature::prepare(const SceneFrameData&) {
    shadows_.historyRecorded = false;
    shadows_.historyClear.reset();
    if (!shadows_.history) return;
    const auto slot = static_cast<unsigned>(view_.currentFrame);
    auto& buffer = shadows_.historyInputs.at(slot);
    device_.allocator->invalidate(buffer, 0, buffer.size);
    const auto* old = static_cast<const std::uint32_t*>(buffer.mapped);
    if (shadows_.historyStatisticsValid[slot]) {
        shadows_.historyRequests += old[20];
        shadows_.historyEligible += old[21];
        shadows_.historyHits += old[22];
        shadows_.historyStatisticsValid[slot] = false;
    }
    const auto count = skin_.sceneInstances.size(), bytes = 96 + 8 * std::max<std::size_t>(1, count);
    if (bytes > buffer.size) {
        auto replacement = device_.allocator->createBuffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
        device_.allocator->destroyBuffer(buffer);
        buffer = replacement;
        SceneDescriptorWriter::updateHistory(
            *device_.rhi, bindings_.descriptors, slot,
            {shadows_.history->buffer(slot ^ 1U, 0), shadows_.history->buffer(slot, 0), buffer});
    }
    std::vector<float> identity;
    identity.reserve(256 + count * 17);
    const auto append = [&](const auto& values) { identity.insert(identity.end(), values.begin(), values.end()); };
    append(view_.viewMatrix);
    append(view_.projectionMatrix);
    append(view_.samplingProjectionMatrix);
    for (const auto& matrix : shadows_.cascadeLightViewProjections)
        append(matrix);
    // Only float records that affect shadow visibility participate. Frame
    // time, unlit grading and optional reference pages are excluded.
    const auto appendRecord = [&](const auto& record) {
        const auto begin = identity.size();
        identity.resize(begin + sizeof(record) / sizeof(float));
        std::memcpy(identity.data() + begin, &record, sizeof(record));
    };
    const auto& camera = view_.staticCamera;
    appendRecord(camera.view);
    appendRecord(camera.lighting);
    appendRecord(camera.face);
    appendRecord(camera.sky);
    appendRecord(camera.ssr);
    append(camera.surface.renderingParameters);
    append(camera.surface.showcaseParameters);
    append(camera.surface.qaParameters);
    append(view_.gizmoTranslation);
    append(view_.gizmoRotation);
    append(view_.gizmoScale);
    identity.push_back(view_.gizmoActive ? 1.F : 0.F);
    identity.push_back(float(view_.selectedPrimitiveIndex));
    std::array<ShadowHistoryDirtyRect, 4> dirty{};
    std::vector<mesh::ShadowHistoryCaster> casters(count);
    std::vector<std::array<std::uint32_t, 2>> ranges(count, {UINT32_MAX, 0});
    ShadowHistoryPrimitiveRanges allocator;
    const VkExtent2D tile{shadows_.cascadeResolution, shadows_.cascadeResolution};
    const auto dirtyBounds = [&](const scene::AxisAlignedBounds& bounds) {
        for (unsigned cascade = 0; cascade < shadows_.activeShadowCascades; ++cascade)
            dirty[cascade].include(shadowHistoryProjectBounds(bounds.minimum, bounds.maximum,
                                                              shadows_.cascadeLightViewProjections[cascade], tile));
    };
    for (const auto& instance : skin_.sceneInstances) {
        const auto& mesh = inventory_.meshes.at(instance.meshKey);
        const auto& pose = skin_.instancePoses.at(instance.sourceIndex);
        const bool animated = std::any_of(skin_.animationFrames.begin(), skin_.animationFrames.end(),
                                          [&](const auto& frame) { return frame.node == instance.nodeId; });
        const bool dynamic = mesh.hasSkin || !mesh.animations.empty() || !mesh.morphRanges.empty() || animated ||
                             pose.morph[0] != 0.F || pose.morph[1] != 0.F || std::signbit(pose.morph[0]) ||
                             std::signbit(pose.morph[1]);
        casters.at(instance.sourceIndex) = {instance.worldBounds, dynamic};
        if (dynamic)
            dirtyBounds(instance.worldBounds);
        else {
            identity.push_back(float(instance.meshKey));
            append(instance.model);
            if (mesh.indices.size() <= UINT32_MAX) {
                const auto indices = static_cast<std::uint32_t>(mesh.indices.size());
                const auto base = allocator.reserve(indices);
                if (base != UINT32_MAX) ranges.at(instance.sourceIndex) = {base, indices};
            }
        }
    }
    for (const auto& previous : shadows_.historyCasters)
        if (previous.dynamic) dirtyBounds(previous.bounds);
    shadows_.historyCasters = std::move(casters);
    const bool unchanged = shadows_.historyView.begin(identity, extent_, view_.temporalSceneGeneration);
    const bool reuse = unchanged && shadows_.historySubmittedSlot && *shadows_.historySubmittedSlot == (slot ^ 1U);
    auto* words = static_cast<std::uint32_t*>(buffer.mapped);
    std::memset(words, 0, static_cast<std::size_t>(bytes));
    words[0] = extent_.width;
    words[1] = extent_.height;
    words[2] = reuse ? 1U : 0U;
    words[3] = static_cast<std::uint32_t>(count);
    for (unsigned cascade = 0; cascade < 4; ++cascade) {
        const auto& rect = dirty[cascade];
        const std::array<float, 4> values{float(rect.left), float(rect.top), float(rect.right), float(rect.bottom)};
        std::memcpy(words + 4 + cascade * 4, values.data(), 16);
    }
    if (count) std::memcpy(words + 24, ranges.data(), count * 8);
    device_.allocator->flush(buffer, 0, bytes);
    shadows_.historyClear = shadows_.history->prepareClear(slot, 0);
}
void ShadowFeature::recordShadowHistoryReady(rhi::ICommandRecorder& commands, unsigned slot) {
    if (!shadows_.history || !shadows_.historyClear) return;
    const auto& previous = shadows_.history->buffer(slot ^ 1U, 0);
    const auto& inputs = shadows_.historyInputs.at(slot);
    commands.bufferBarrier({previous.buffer, 0, previous.size, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_MEMORY_WRITE_BIT,
                            VK_ACCESS_SHADER_READ_BIT});
    commands.bufferBarrier({inputs.buffer, 0, inputs.size, VK_PIPELINE_STAGE_HOST_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_HOST_WRITE_BIT,
                            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT});
    shadows_.history->recordClear(commands, *shadows_.historyClear);
    shadows_.historyClear.reset();
    shadows_.historyRecorded = true;
}
void ShadowFeature::onFrameSubmitted(std::uint64_t submission) noexcept {
    if (shadows_.history && shadows_.historyRecorded && submission > shadows_.historySubmission) {
        shadows_.historyView.commit();
        shadows_.historySubmittedSlot = static_cast<unsigned>(view_.currentFrame);
        shadows_.historySubmission = submission;
        shadows_.historyStatisticsValid.at(view_.currentFrame) = true;
    } else
        shadows_.historyView.invalidate();
    shadows_.historyRecorded = false;
    shadows_.historyClear.reset();
}
} // namespace azurerender
