#include "render/scene_passes/SceneDescriptorWriter.hpp"
#include "scenes/mesh/ReflectionFeature.hpp"
#include "scenes/mesh/MeshInventory.hpp"
#include "scenes/mesh/MeshViewData.hpp"
#include "scenes/mesh/MeshMaterialResources.hpp"
#include "scenes/mesh/MeshDrawEncoder.hpp"
#include "scenes/mesh/SkinningAndCullingFeature.hpp"
#include "scenes/mesh/SurfaceResources.hpp"
#include "render/MotionVectorTarget.hpp"
#include "render/RenderMath.hpp"
#include "render/MaterialPipelinePolicy.hpp"
#include "resources/BinaryFile.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <cstring>
#include <cmath>

namespace azurerender {
void ReflectionFeature::declarePasses(RenderGraph& graph, const SceneGraphResources& resources,
                                      const RenderContext& context, RenderGraphBlackboard& board) {
    const auto& geometry = board.require(characterGeometry);
    const auto frozenContext = geometry.context;
    const auto frozenInstances = geometry.instances;
    const auto& [snapshotDepth, overlayDepth, snapshotColor, gpuTransparentResource] =
        board.require(characterReflectionInputs);
    std::array<RenderGraph::ResourceId, 2> reflectionMotionResources{};
    if (reflection_.screenReflectionTemporalPrepared() && reflection_.active[context.currentFrame]) {
        if (context.motionOutput) {
            if (resources.motion == UINT32_MAX || resources.motionSurfaceDepth == UINT32_MAX)
                throw std::invalid_argument("Shared reflection motion requires imported view outputs");
            reflectionMotionResources = {resources.motion, resources.motionSurfaceDepth};
        } else {
            rhi::ImageBarrierDesc initial;
            initial.image = skin_.motion.target()->image().image;
            reflectionMotionResources[0] = graph.importImage("character-reflection-motion", initial);
            initial.image = skin_.motion.target()->surfaceDepthImage().image;
            reflectionMotionResources[1] = graph.importImage("character-reflection-surface-depth", initial);
        }
        const auto motion = graph.addCommandPass(
            "character-reflection-motion",
            [this, frozenContext, draws = skin_.motion.reflections()](rhi::ICommandRecorder& commands) {
                skin_.motion.encoder().recordToFramebuffer(commands, frozenContext->currentFrame,
                                                           reflectionMotionFramebuffer(frozenContext->currentFrame),
                                                           frozenContext->renderExtent, draws);
            });
        skinningFeature_.declareMotionInputs(graph, motion, context, geometry, mesh::optionalResource(board, characterOutline));
        graph.attachment(motion, snapshotDepth, RenderGraphUsage::DepthReadAttachment,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        for (auto resource : reflectionMotionResources)
            graph.attachment(motion, resource, RenderGraphUsage::ColorAttachment,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    std::optional<RenderGraph::ResourceId> reflectionResource;
    if (reflection_.screenReflectionPrepared() && reflection_.active[context.currentFrame]) {
        const auto slot = context.currentFrame;
        std::optional<RenderGraph::ResourceId> currentLayer;
        if (reflection_.projectedHistoryLayerPass) {
            rhi::ImageBarrierDesc layerInitial{};
            layerInitial.image = reflection_.projectedHistoryLayer[slot].image.image;
            const auto layer = graph.importImage("character-projected-history-layer", layerInitial);
            if (!reflectionHistoryAvailable(slot) && currentProjectedLayer(inventory_.meshes)) currentLayer = layer;
            const auto pass = graph.addGraphicsPass(
                "character-projected-history-layer", projectedHistoryLayerBegin(context),
                [this, frozenContext, frozenInstances](rhi::ICommandRecorder& commands) {
                    draws_.recordMainDraws(*frozenContext, MeshDrawEncoder::MainStage::Transparent,
                                           *frozenInstances, 0, static_cast<std::size_t>(-1), commands, nullptr,
                                           true);
                });
            graph.attachment(pass, layer, RenderGraphUsage::ColorAttachment,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            graph.attachment(pass, snapshotDepth, RenderGraphUsage::DepthReadAttachment,
                             VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
            graph.use(pass, overlayDepth, RenderGraphUsage::Sampled, false);
            geometry.use(graph, pass, true);
            if (gpuTransparentResource)
                graph.use(pass, *gpuTransparentResource, RenderGraphUsage::IndexBuffer, false);
        }
        const auto output = reflection_.screenReflectionOutput(slot);
        rhi::ImageBarrierDesc initial{};
        initial.image = output.image;
        reflectionResource = graph.importImage("character-filtered-reflection", initial);
        const auto view = reflection_.views[slot];
        const auto settings = reflection_.settings[slot];
        const ReflectionTraceInputs inputs{surface_.overlaySceneDepth[slot].view, surface_.opaqueColor[slot].view,
                                           context.renderExtent.width, context.renderExtent.height};
        const auto producer = graph.addCommandPass(
            "character-compute-reflection",
            [this, slot, view, settings, inputs](rhi::ICommandRecorder& commands) {
                recordScreenReflection(commands, slot, inputs, view, settings);
            },
            true);
        graph.use(producer, overlayDepth, RenderGraphUsage::ComputeSampled, false);
        graph.use(producer, snapshotColor, RenderGraphUsage::ComputeSampled, false);
        if (currentLayer) graph.use(producer, *currentLayer, RenderGraphUsage::ComputeSampled, false);
        if (reflection_.screenReflectionTemporalPrepared())
            graph.use(producer, reflectionMotionResources[0], RenderGraphUsage::ComputeSampled, false);
        if (reflection_.projectedReflectionHistoryPrepared && reflectionHistoryAvailable(slot)) {
            rhi::ImageBarrierDesc previous;
            previous.image = surface_.opaqueColor[reflection_.historySlot].image.image;
            previous.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            previous.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            previous.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            graph.use(producer, graph.importImage("character-reflection-previous-color", previous),
                      RenderGraphUsage::ComputeSampled, false);
            if (reflection_.projectedHistoryLayerPass) {
                previous.image = reflection_.projectedHistoryLayer[reflection_.historySlot].image.image;
                graph.use(producer, graph.importImage("character-reflection-previous-layer", previous),
                          RenderGraphUsage::ComputeSampled, false);
            }
        }
        graph.write(producer, *reflectionResource);
    }
    board.publish(characterReflection, reflectionResource);
}

void ReflectionFeature::createScreenReflectionResources(const RenderContext& context) {
    destroyScreenReflectionResources();
    rhi::GpuBuffer staging{};
    try {
        staging = device_.allocator->createBuffer(16, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
        std::memset(staging.mapped, 0, 16);
        device_.allocator->flush(staging, 0, 16);
        reflection_.fallback = device_.allocator->createImage2D(
            1, 1, VK_FORMAT_R32G32B32A32_SFLOAT, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        device_.rhi->transitionImageLayout(reflection_.fallback, VK_IMAGE_LAYOUT_UNDEFINED,
                                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1);
        device_.rhi->copyBufferToImage(staging, reflection_.fallback, 1, 1, 1, 16);
        device_.rhi->executeOneShot([&](rhi::ICommandRecorder& commands) {
            commands.imageBarrier({reflection_.fallback.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   VK_IMAGE_LAYOUT_GENERAL, 1, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                                   VK_ACCESS_SHADER_READ_BIT});
        });
        device_.allocator->destroyBuffer(staging);
        reflection_.fallbackView = device_.rhi->createImageView(
            reflection_.fallback.image, VK_FORMAT_R32G32B32A32_SFLOAT, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        reflection_.preparation = "initial-setting-disabled";
        reflection_.algorithmRequest = context.renderSettings
                                           ? context.renderSettings->screenSpaceReflection.algorithm
                                           : ScreenSpaceReflectionAlgorithm::Linear;
        if (!context.renderSettings || !context.renderSettings->screenSpaceReflection.enabled) return;
        reflection_.preparation = "queue-without-compute";
        if (!context.computeShaders) return;
        reflection_.preparation = "depth-only-snapshot";
        if (surface_.surfaceFormat != VK_FORMAT_R32G32B32A32_SFLOAT) return;
        constexpr unsigned resolutionDivisor = 2;
        if (reflection_.algorithmRequest == ScreenSpaceReflectionAlgorithm::Projected) {
            if (ProjectedScreenReflectionGpu::supported(*device_.rhi, context.renderExtent,
                                                        mesh::kMaxFramesInFlight, 7, resolutionDivisor)) {
                try {
                    reflection_.projectedReflections = std::make_unique<ProjectedScreenReflectionGpu>(
                        *device_.rhi, context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight),
                        ProjectedScreenReflectionShaders::load(bindings_.shaderDirectory), 7, resolutionDivisor);
                    reflection_.preparation = "projected-compute";
                    reflection_.historyPreparation = "multisample-motion-unavailable";
                    const auto pixels = std::uint64_t(context.renderExtent.width) * context.renderExtent.height;
                    if (context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT) {
                        if (context.descriptorLimits.maxPerStageDescriptorStorageBuffers &&
                            context.descriptorLimits.maxPerStageDescriptorStorageBuffers < 6)
                            reflection_.historyPreparation = "geometry-storage-limits";
                        else if (!context.motionOutput &&
                                 pixels > MotionVectorTarget::kMaximumBytes / MotionVectorTarget::kBytesPerPixel)
                            reflection_.historyPreparation = "motion-budget";
                        else
                            try {
                                createReflectionMotionResources(context);
                                reflection_.projectedReflectionHistoryPrepared = true;
                                reflection_.historyPreparation = "projected-temporal";
                            } catch (const std::exception& error) {
                                destroyReflectionHistoryResources();
                                reflection_.historyPreparation = error.what();
                            }
                    }
                    if (reflection_.projectedReflectionHistoryPrepared) createProjectedHistoryLayer(context);
                    return;
                } catch (const std::exception& error) {
                    reflection_.projectedReflections.reset();
                    reflection_.fallbackReason = error.what();
                }
            } else
                reflection_.fallbackReason = "projected-formats-or-budget";
        }
        reflection_.preparation = "resource-limits";
        if (!ScreenReflectionGpu::supported(*device_.rhi, context.renderExtent, mesh::kMaxFramesInFlight, 7,
                                            ReflectionPyramidPrecision::PreferPacked, resolutionDivisor))
            return;
        bool temporal = context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT;
        reflection_.historyPreparation = temporal ? "resource-limits" : "multisample-motion-unavailable";
        if (temporal && context.descriptorLimits.maxPerStageDescriptorStorageBuffers &&
            context.descriptorLimits.maxPerStageDescriptorStorageBuffers < 6) {
            temporal = false;
            reflection_.historyPreparation = "geometry-storage-limits";
        }
        const auto pixels = std::uint64_t(context.renderExtent.width) * context.renderExtent.height;
        if (temporal && !context.motionOutput &&
            pixels > MotionVectorTarget::kMaximumBytes / MotionVectorTarget::kBytesPerPixel) {
            temporal = false;
            reflection_.historyPreparation = "motion-budget";
        }
        const auto halfPixels = std::uint64_t(std::max(1U, context.renderExtent.width / 2)) *
                                std::max(1U, context.renderExtent.height / 2);
        if (temporal && halfPixels * mesh::kMaxFramesInFlight >
                            ReflectionReprojectionGpu::kMaximumBytes / ReflectionReprojectionGpu::kBytesPerPixel) {
            temporal = false;
            reflection_.historyPreparation = "history-budget";
        }
        if (temporal &&
            !ScreenReflectionGpu::supported(*device_.rhi, context.renderExtent, mesh::kMaxFramesInFlight, 7,
                                            ReflectionPyramidPrecision::PreferPacked, resolutionDivisor, true)) {
            temporal = false;
            reflection_.historyPreparation = "combined-budget";
        }
        const auto shaders = ScreenReflectionShaders::load(bindings_.shaderDirectory);
        if (temporal) {
            try {
                createReflectionMotionResources(context);
                reflection_.reprojection = std::make_unique<ReflectionReprojectionGpu>(
                    *device_.rhi, context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight),
                    readBinaryFile(bindings_.shaderDirectory + "/reflection_reprojection.comp.spv"),
                    resolutionDivisor);
                reflection_.screenReflections = std::make_unique<ScreenReflectionGpu>(
                    *device_.rhi, context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight), shaders, 7,
                    ReflectionPyramidPrecision::PreferPacked, resolutionDivisor, true);
                reflection_.historyPreparation = "temporal";
            } catch (const std::exception& error) {
                destroyReflectionHistoryResources();
                reflection_.screenReflections.reset();
                temporal = false;
                reflection_.historyPreparation = error.what();
            }
        }
        if (!temporal)
            reflection_.screenReflections = std::make_unique<ScreenReflectionGpu>(
                *device_.rhi, context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight), shaders, 7,
                ReflectionPyramidPrecision::PreferPacked, resolutionDivisor);
        reflection_.preparation = "compute";
    } catch (...) {
        device_.allocator->destroyBuffer(staging);
        destroyScreenReflectionResources();
        throw;
    }
}
void ReflectionFeature::destroyScreenReflectionResources() {
    reflection_.projectedReflections.reset();
    reflection_.screenReflections.reset();
    reflection_.descriptorPublished.fill(false);
    reflection_.active.fill(false);
    reflection_.shadingActive.fill(false);
    reflection_.fallbackReason.clear();
    destroyReflectionHistoryResources();
    if (reflection_.fallbackView) device_.rhi->destroyImageView(reflection_.fallbackView);
    reflection_.fallbackView = VK_NULL_HANDLE;
    device_.allocator->destroyImage(reflection_.fallback);
}
void ReflectionFeature::destroyReflectionHistoryResources() {
    destroyProjectedHistoryLayer();
    for (auto& framebuffer : reflection_.motionFramebuffers) {
        if (framebuffer) device_.rhi->destroyFramebuffer(framebuffer);
        framebuffer = VK_NULL_HANDLE;
    }
    reflection_.reprojection.reset();
    if (reflection_.ownedMotion && skin_.motion.target() == reflection_.ownedMotion.get())
        skin_.motion.releaseTarget();
    reflection_.ownedMotion.reset();
    reflection_.pendingSlot.reset();
    reflection_.pendingView.reset();
    reflection_.projectedReflectionHistoryPrepared = false;
    reflection_.historyView = {};
    reflection_.pendingJitterUv = {};
    reflection_.historyJitterUv = {};
    reflection_.motionUvOffsets = {};
    reflection_.inputSubmissions = {};
    reflection_.historySubmission = 0;
    reflection_.historySlot = 0;
    reflection_.historyValid.fill(false);
    reflection_.historyPreparation = "not-requested";
}
void ReflectionFeature::createProjectedHistoryLayer(const RenderContext& context) {
    const auto marked = [](const LoadedAsset& asset) {
        return std::any_of(asset.materials.begin(), asset.materials.end(), projectedHistoryOverlay);
    };
    if (std::none_of(inventory_.meshes.begin(), inventory_.meshes.end(), marked)) return;
    constexpr auto format = VK_FORMAT_R16G16B16A16_SFLOAT;
    constexpr auto usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    constexpr std::uint64_t budget = 128ULL * 1024 * 1024;
    const auto bytes =
        std::uint64_t(context.renderExtent.width) * context.renderExtent.height * 8 * mesh::kMaxFramesInFlight;
    if (!context.depthTestEnabled || bytes > budget || !device_.rhi->supportsSampledImage(format, false) ||
        !(device_.rhi->imageSampleCounts(format, usage) & VK_SAMPLE_COUNT_1_BIT)) {
        reflection_.historyPreparation = "projected-temporal-color-layer-unavailable";
        return;
    }
    try {
        constexpr auto read = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        rhi::RenderPassDesc pass;
        pass.depthAttachment = 1;
        pass.depthReadOnly = true;
        pass.externalReadDependency = true;
        pass.attachments = {
            {format, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false},
            {context.depthFormat, read, read, false, true, true, true}};
        reflection_.projectedHistoryLayerPass = device_.rhi->createRenderPass(pass);
        for (unsigned slot = 0; slot < mesh::kMaxFramesInFlight; ++slot) {
            auto& layer = reflection_.projectedHistoryLayer[slot];
            layer.image = device_.allocator->createImage2D(context.renderExtent.width, context.renderExtent.height,
                                                           format, usage);
            layer.view = device_.rhi->createImageView(layer.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
            reflection_.projectedHistoryLayerFrames[slot] =
                device_.rhi->createFramebuffer({reflection_.projectedHistoryLayerPass,
                                                {layer.view, surface_.overlayDepthViews[slot]},
                                                context.renderExtent.width,
                                                context.renderExtent.height});
        }
    } catch (const std::exception& error) {
        destroyProjectedHistoryLayer();
        reflection_.historyPreparation = "projected-temporal-color-layer: " + std::string(error.what());
    }
}
void ReflectionFeature::destroyProjectedHistoryLayer() noexcept {
    if (!device_.rhi) return;
    for (unsigned slot = 0; slot < mesh::kMaxFramesInFlight; ++slot) {
        auto& framebuffer = reflection_.projectedHistoryLayerFrames[slot];
        if (framebuffer) device_.rhi->destroyFramebuffer(framebuffer);
        framebuffer = {};
        auto& layer = reflection_.projectedHistoryLayer[slot];
        if (layer.view) device_.rhi->destroyImageView(layer.view);
        if (layer.image.image) device_.allocator->destroyImage(layer.image);
        layer = {};
    }
    if (reflection_.projectedHistoryLayerPass)
        device_.rhi->destroyRenderPass(reflection_.projectedHistoryLayerPass);
    reflection_.projectedHistoryLayerPass = {};
}
rhi::RenderPassBeginDesc ReflectionFeature::projectedHistoryLayerBegin(const RenderContext& context) const {
    rhi::RenderPassBeginDesc begin;
    begin.renderPass = reflection_.projectedHistoryLayerPass;
    begin.framebuffer = reflection_.projectedHistoryLayerFrames.at(context.currentFrame);
    begin.extent = context.renderExtent;
    begin.clearValues = {VkClearValue{}};
    return begin;
}
void ReflectionFeature::createReflectionMotionResources(const RenderContext& context) {
    if (!context.motionOutput)
        reflection_.ownedMotion = std::make_unique<MotionVectorTarget>(
            *device_.rhi, *device_.allocator, context.renderExtent, context.depthFormat,
            std::vector<VkImageView>(surface_.overlayDepthViews.begin(), surface_.overlayDepthViews.end()));
    auto* motion = context.motionOutput ? context.motionOutput : reflection_.ownedMotion.get();
    if (context.motionOutput)
        for (unsigned frame = 0; frame < mesh::kMaxFramesInFlight; ++frame)
            reflection_.motionFramebuffers[frame] = device_.rhi->createFramebuffer(
                {motion->renderPass(),
                 {motion->view(), motion->surfaceDepthView(), surface_.overlayDepthViews[frame]},
                 context.renderExtent.width,
                 context.renderExtent.height});
}
bool ReflectionFeature::reflectionHistoryAvailable(unsigned slot) const noexcept {
    const auto* temporal = view_.state.temporalFrame;
    return temporal && temporal->previous && reflection_.historySubmission &&
           temporal->previousSubmission == reflection_.historySubmission && reflection_.historySlot != slot;
}
VkFramebuffer ReflectionFeature::reflectionMotionFramebuffer(unsigned slot) const {
    return reflection_.ownedMotion ? reflection_.ownedMotion->framebuffer(slot)
                                   : reflection_.motionFramebuffers.at(slot);
}
void ReflectionFeature::recordScreenReflection(rhi::ICommandRecorder& commands, unsigned slot,
                                               const ReflectionTraceInputs& inputs, const ReflectionTraceView& view,
                                               const ScreenSpaceReflectionSettings& settings) {
    if (reflection_.projectedReflections) {
        ProjectedScreenReflectionParameters parameters;
        parameters.maxSteps = settings.maxSteps;
        parameters.edgeFade = settings.edgeFade;
        parameters.maxRoughness = settings.maxRoughness;
        parameters.strength = settings.strength;
        const std::array<float, 2> jitterUv{view_.samplingJitter[0] / inputs.width,
                                            view_.samplingJitter[1] / inputs.height};
        const bool valid = reflection_.projectedReflectionHistoryPrepared && reflectionHistoryAvailable(slot);
        ProjectedScreenReflectionHistory history;
        if (valid) {
            history = {reflection_.historySlot, surface_.opaqueColor[reflection_.historySlot].view,
                       reflection_.historyView, reflection_.projectedHistoryLayer[reflection_.historySlot].view};
            for (unsigned axis = 0; axis < 2; ++axis)
                parameters.motionUvOffset[axis] = jitterUv[axis] - reflection_.historyJitterUv[axis];
            parameters.requireTrackedMotion = true;
        }
        reflection_.projectedReflections->record(
            commands, slot,
            {inputs.surface,
             inputs.color,
             reflection_.projectedReflectionHistoryPrepared ? skin_.motion.target()->view() : VK_NULL_HANDLE,
             {inputs.width, inputs.height},
             !valid && reflection_.projectedHistoryLayerPass && currentProjectedLayer(inventory_.meshes)
                 ? reflection_.projectedHistoryLayer[slot].view
                 : VK_NULL_HANDLE},
            view, parameters, valid ? &history : nullptr);
        reflection_.historyValid[slot] = valid;
        reflection_.motionUvOffsets[slot] = parameters.motionUvOffset;
        reflection_.inputSubmissions[slot] = valid ? reflection_.historySubmission : 0;
        if (reflection_.projectedReflectionHistoryPrepared) {
            reflection_.pendingSlot = slot;
            reflection_.pendingView = view;
            reflection_.pendingJitterUv = jitterUv;
        }
        return;
    }
    if (!reflection_.reprojection) {
        reflection_.screenReflections->record(commands, slot, inputs, view, settings);
        return;
    }
    const auto* temporal = view_.state.temporalFrame;
    const bool valid = reflectionHistoryAvailable(slot);
    ReflectionReprojectionParameters parameters;
    parameters.historyValid = valid;
    if (temporal) {
        const auto& projection = temporal->previous ? temporal->previous->projection : temporal->current.projection;
        parameters.previousDepthProjection = {projection[10], projection[14], projection[11], projection[15]};
    }
    reflection_.reprojection->record(
        commands, slot,
        {inputs.surface, skin_.motion.target()->view(),
         valid ? reflection_.reprojection->output(reflection_.historySlot).motion : VK_NULL_HANDLE, inputs.width,
         inputs.height},
        parameters);
    const auto reprojection = reflection_.reprojection->output(slot);
    ScreenReflectionHistoryInputs history;
    history.motion = reprojection.motion;
    history.acceptance = reprojection.acceptance;
    history.parameters.historyValid = valid;
    if (valid) {
        const auto previous = reflection_.screenReflections->history(reflection_.historySlot);
        history.previousColor = previous.color;
        history.previousConfidence = previous.confidence;
        history.previousSourceHit = reflection_.screenReflections->sourceHit(reflection_.historySlot);
    }
    reflection_.screenReflections->record(commands, slot, inputs, view, settings, &history);
    reflection_.historyValid[slot] = valid;
    reflection_.inputSubmissions[slot] = valid ? reflection_.historySubmission : 0;
    reflection_.pendingSlot = slot;
}
void ReflectionFeature::publishScreenReflectionOutput(unsigned frame) {
    if (reflection_.descriptorPublished.at(frame)) return;
    const auto output = reflection_.screenReflectionOutput(frame);
    SceneDescriptorWriter::publishReflection(*device_.rhi, bindings_.descriptors, frame, output.view, output.layout,
                                             surface_.opaqueSsrResolveSets.at(frame),
                                             reflection_.descriptorPublished[frame]);
}
ReflectionFilterOutput mesh::ReflectionResources::screenReflectionOutput(unsigned slot) const {
    if (projectedReflections) return projectedReflections->output(slot);
    if (screenReflections) return screenReflections->output(slot);
    throw std::logic_error("Screen reflection output requires a prepared producer");
}
const char* ReflectionFeature::screenReflectionProducer(unsigned slot) const {
    if (!reflection_.shadingActive.at(slot)) return "disabled";
    if (!reflection_.active.at(slot)) return "fragment";
    if (reflection_.projectedReflections)
        return reflection_.historyValid.at(slot) ? "projected-history" : "projected-current-frame";
    return reflection_.reprojection ? "linear-temporal" : "linear-current-frame";
}
std::string ReflectionFeature::screenReflectionFallback(unsigned slot) const {
    if (!reflection_.shadingActive.at(slot)) return {};
    if (!reflection_.screenReflectionPrepared()) return reflection_.preparation;
    if (reflection_.settings.at(slot).algorithm != reflection_.algorithmRequest) return "resource-rebuild-required";
    const auto& projection = reflection_.views.at(slot).projection;
    if (reflection_.projectedReflections &&
        (projection[11] != -1 || projection[15] != 0 || projection[10] >= -1 || projection[14] >= 0))
        return "perspective-finite-depth-required";
    return reflection_.fallbackReason;
}
} // namespace azurerender
