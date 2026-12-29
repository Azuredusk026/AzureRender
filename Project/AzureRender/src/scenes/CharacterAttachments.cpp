#include "scenes/CharacterSceneRenderer.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/ReferenceFmaShader.hpp"
#include "render/SceneReferenceObjectVisibility.hpp"
#include "resources/BinaryFile.hpp"
#include "scenes/CharacterProgramOptions.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {

void CharacterSceneRenderer::configureOcclusionExtent(const RenderContext& context) {
    skin_.occlusion.configure(*device_.rhi, *device_.allocator,
                         {static_cast<unsigned>(mesh::kMaxFramesInFlight), context.renderExtent,
                          context.scenePassDescription, context.depthFormat, context.computeShaders,
                          context.gpuCulling, context.depthTestEnabled, context.rasterizationSamples});
}

SceneOcclusionPass::Attachments CharacterSceneRenderer::occlusionAttachments(const RenderContext& context) const {
    return {context.scenePassDescription.get(),
            context.sceneFramebuffer,
            context.sceneDepthImage,
            context.sceneDepthView,
            context.sceneColorImages,
            context.renderExtent,
            context.rasterizationSamples,
            context.depthTestEnabled,
            surface_.singlePassOpaqueActive};
}

bool CharacterSceneRenderer::mainDepthSplitActive(const RenderContext& context) const {
    return !outline_.localPass && skin_.occlusion.prepared(context.currentFrame) &&
           skin_.occlusion.active(context.currentFrame, occlusionAttachments(context));
}

VkFormat CharacterSceneRenderer::snapshotSurfaceFormat(const RenderContext& context) const {
    const auto surfaceUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const auto needsScreenNormal = [](const LoadedAsset& mesh) {
        return std::any_of(mesh.materials.begin(), mesh.materials.end(), [](const AssetMaterial& material) {
            return material.nprDiffuse.screenLightingNormal;
        });
    };
    const bool screenNormals = std::any_of(inventory_.meshes.begin(), inventory_.meshes.end(), needsScreenNormal);
    const bool requested =
        screenNormals || (context.renderSettings && context.renderSettings->screenSpaceReflection.enabled);
    const bool multisample = context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT;
    const bool fits = !multisample || std::uint64_t(context.renderExtent.width) * context.renderExtent.height *
                                              (context.depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ? 32U : 28U) *
                                              context.rasterizationSamples * mesh::kMaxFramesInFlight <=
                                          SceneMultisampling::kMaximumBytes;
    const auto supported = device_.rhi->imageSampleCounts(VK_FORMAT_R32G32B32A32_SFLOAT, surfaceUsage);
    const bool available = requested && fits && (supported & context.rasterizationSamples) &&
                           device_.rhi->supportsSampledImage(VK_FORMAT_R32G32B32A32_SFLOAT, false);
    if (screenNormals && !available)
        throw std::runtime_error("Screen surface normal snapshot exceeds format, sample or memory capabilities");
    return available ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R32_SFLOAT;
}

void CharacterSceneRenderer::createOverlayDepth(const RenderContext& context) {
    configureOcclusionExtent(context);
    view_.rasterizationSamples = context.rasterizationSamples;
    reflection_.surfaceFormat = snapshotSurfaceFormat(context);
    outline_.maskViewExtent = context.renderExtent;
    outline_.maskMaxDimension = context.descriptorLimits.maxImageDimension2D;
    rhi::RenderPassDesc maskPass;
    maskPass.attachments = {{VK_FORMAT_R8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false}};
    maskPass.attachments[0].samples = context.rasterizationSamples;
    maskPass.externalReadDependency = true;
    outline_.maskPass = device_.rhi->createRenderPass(maskPass);
    initializeShadowHistory(context);
    if (surface_.surfaceRadianceCapable && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        SurfaceRadianceCache::supported(*device_.rhi, context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight)))
        try {
            surface_.surfaceRadiance = std::make_unique<SurfaceRadianceCache>(
                *device_.rhi, context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight),
                SurfaceRadianceCache::kMaximumBytes, kSurfaceRadianceDiagnostics, kSurfaceRadianceFrameSelection,
                kSurfaceRadianceFrameSelection ? 65536U : 0U,
                (kSurfaceRadianceFrameSelection && kSurfaceRadianceDiagnostics) ? 16U : 0U);
        } catch (const std::exception& error) {
            RuntimeDiagnostics::instance().info("render", std::string("Surface radiance allocation fallback: ") +
                                                              error.what());
        }
    surface_.singlePassOpaquePrepared = false;
    surface_.singlePassOpaqueActive = false;
    surface_.singlePassNormalFormat = context.normalFormat;
    // Resolve can reuse the snapshot's hardware depth only if every shell
    // covering that depth also contributes color over exactly the same area.
    const auto needsIndependentDepth = [](const LoadedAsset& mesh) {
        return std::any_of(mesh.materials.begin(), mesh.materials.end(), [](const AssetMaterial& m) {
            const auto& outline = m.outlineSurface;
            return outline.present && outline.depthPrepass && m.alphaMode != AssetAlphaMode::Blend &&
                   m.materialClass != AssetMaterialClass::Overlay &&
                   (outline.maskInstanceInterior || !(m.materialFeatures & MaterialFeatureSilhouetteOutline));
        });
    };
    const bool separateShellDepth =
        outline_.projectionEnabled && std::any_of(inventory_.meshes.begin(), inventory_.meshes.end(), needsIndependentDepth);
    if (!separateShellDepth && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT && !surface_.surfaceRadiance &&
        context.depthTestEnabled && context.normalFormat != VK_FORMAT_UNDEFINED &&
        (context.descriptorLimits.maxColorAttachments == 0 ||
         context.descriptorLimits.maxColorAttachments >= 5) &&
        device_.rhi->supportsSampledImage(context.normalFormat, false) &&
        device_.rhi->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT, false)) {
        surface_.singlePassOpaquePrepared = true;
    }
    rhi::RenderPassDesc pass;
    pass.attachments = {{context.sceneColorFormat, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false},
                        {reflection_.surfaceFormat, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false},
                        {context.depthFormat, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, true, true, true}};
    if (surface_.surfaceRadiance)
        for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
            pass.attachments.push_back({SurfaceRadianceCache::format(kind), VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
    else if (surface_.singlePassOpaquePrepared) {
        pass.attachments.push_back({surface_.singlePassNormalFormat, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
        pass.attachments.push_back({VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
        pass.attachments.push_back({VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
    }
    pass.depthAttachment = 2;
    pass.externalReadDependency = true;
    surface_.overlayDepthPass = device_.rhi->createRenderPass(pass);
    createSnapshotAttachments(context);
    if (surface_.surfaceRadiance && kSurfaceRadianceFrameSelection) {
        surface_.radianceSelection.initialize(*device_.rhi, *device_.allocator, *surface_.surfaceRadiance,
                                      static_cast<unsigned>(mesh::kMaxFramesInFlight), context.renderExtent,
                                      context.depthFormat, context.scenePassDescription.get(), bindings_.shaderDirectory);
    }
    reflection_.planarIndex = PlanarReflectionView::select(view_.scene);
    reflection_.planarSources.reset(view_.scene, reflection_.planarIndex);
    if (reflection_.planarIndex) {
        const auto& plane = *view_.scene.nodes[*reflection_.planarIndex].renderComponents->get<scene::PlanarReflector>();
        reflection_.planar = std::make_unique<PlanarReflectionGpu>(*device_.rhi, mesh::kMaxFramesInFlight, context.renderExtent,
                                                        context.depthFormat, plane);
        const auto extent = reflection_.planar->extent();
        RuntimeDiagnostics::instance().info("render", "Planar reflection target: " +
                                           std::to_string(extent.width) + "x" + std::to_string(extent.height));
    }
    createScreenReflectionResources(context);
    if (surface_.singlePassOpaquePrepared) {
        createOpaqueSsrResolveDescriptors();
        writeOpaqueSsrResolveDescriptors();
    }
    const auto slots = static_cast<unsigned>(mesh::kMaxFramesInFlight);
    const auto range = context.descriptorLimits.maxStorageBufferRange;
    if (!surface_.singlePassOpaquePrepared && surface_.opaqueRadianceCapable && screenReflectionPrepared() &&
        bindings_.computeSkinningEnabled && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        OpaqueRadianceCache::fits(context.renderExtent, slots, range)) {
        try {
            surface_.opaqueRadiance = std::make_unique<OpaqueRadianceCache>(
                *device_.rhi, context.renderExtent, slots, range,
                readBinaryFile(bindings_.shaderDirectory + "/shadow_history_clear.comp.spv"));
        } catch (const std::exception& error) {
            RuntimeDiagnostics::instance().info("render",
                                                std::string("Opaque radiance storage fallback: ") + error.what());
        }
    }
    if (shadows_.objectShadowPrepared) {
        constexpr auto format = VK_FORMAT_R32_UINT;
        surface_.referenceObjectIdFallback =
            device_.allocator->createImage2D(1, 1, format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        surface_.referenceObjectIdFallbackView =
            device_.rhi->createImageView(surface_.referenceObjectIdFallback.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        device_.rhi->executeOneShot([image = surface_.referenceObjectIdFallback.image](rhi::ICommandRecorder& commands) {
            commands.imageBarrier({image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                                   VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                   VK_ACCESS_TRANSFER_WRITE_BIT});
            commands.clearColorImage(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, {});
            commands.imageBarrier({image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 1, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                                   VK_ACCESS_SHADER_READ_BIT});
        });
    }
    const auto demand = referenceDemand(context);
    if (demand.depth) {
        const bool stencil = std::any_of(inventory_.meshes.begin(), inventory_.meshes.end(), [](const auto& mesh) {
            return SceneReferenceDepthPass::usesStencil(mesh);
        });
        surface_.referencePass.initialize(*device_.rhi, demand,
                                  {context.renderExtent, static_cast<unsigned>(mesh::kMaxFramesInFlight), stencil,
                                   bindings_.shaderDirectory, context.referenceObjectVisibilityNumerics});
    }
}

void CharacterSceneRenderer::createSnapshotAttachments(const RenderContext& context,
                                                        SceneMultisampling::SourcePassLease previous) {
    for (std::size_t frame = 0; frame < mesh::kMaxFramesInFlight; ++frame) {
        auto& color = surface_.opaqueColor[frame];
        color.image = device_.allocator->createImage2D(context.renderExtent.width, context.renderExtent.height,
                                                context.sceneColorFormat,
                                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        color.view =
            device_.rhi->createImageView(color.image.image, context.sceneColorFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        auto& target = surface_.overlaySceneDepth[frame];
        target.image = device_.allocator->createImage2D(
            context.renderExtent.width, context.renderExtent.height, reflection_.surfaceFormat,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        target.view =
            device_.rhi->createImageView(target.image.image, reflection_.surfaceFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        rhi::SamplerDesc sampler;
        sampler.filter = VK_FILTER_NEAREST;
        sampler.addressU = sampler.addressV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        target.sampler = device_.rhi->createSampler(sampler);
        auto& depth = surface_.overlayDepthAttachments[frame];
        const VkImageUsageFlags depthUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                             (surface_.singlePassOpaquePrepared ? VK_IMAGE_USAGE_SAMPLED_BIT : 0U);
        depth = device_.allocator->createImage2D(context.renderExtent.width, context.renderExtent.height,
                                          context.depthFormat, depthUsage);
        surface_.overlayDepthViews[frame] =
            device_.rhi->createImageView(depth.image, context.depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
        std::vector<VkImageView> attachments{color.view, target.view, surface_.overlayDepthViews[frame]};
        if (surface_.surfaceRadiance)
            for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
                attachments.push_back(surface_.surfaceRadiance->texture(static_cast<unsigned>(frame), kind).view);
        else if (surface_.singlePassOpaquePrepared) {
            const auto createTarget = [&](mesh::GpuTexture& out, VkFormat format) {
                out.image =
                    device_.allocator->createImage2D(context.renderExtent.width, context.renderExtent.height, format,
                                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
                out.view = device_.rhi->createImageView(out.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
            };
            createTarget(surface_.singlePassNormal[frame], surface_.singlePassNormalFormat);
            createTarget(surface_.singlePassSsrResponse[frame], VK_FORMAT_R16G16B16A16_SFLOAT);
            createTarget(surface_.singlePassSsrAmbient[frame], VK_FORMAT_R16G16B16A16_SFLOAT);
            attachments.push_back(surface_.singlePassNormal[frame].view);
            attachments.push_back(surface_.singlePassSsrResponse[frame].view);
            attachments.push_back(surface_.singlePassSsrAmbient[frame].view);
        }
        surface_.overlayDepthFramebuffers[frame] = device_.rhi->createFramebuffer(
            {surface_.overlayDepthPass, attachments, context.renderExtent.width, context.renderExtent.height});
    }
    if (context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT) {
        std::vector<SceneMultisampleDestination> destinations;
        for (unsigned frame = 0; frame < mesh::kMaxFramesInFlight; ++frame)
            destinations.push_back(
                {{surface_.opaqueColor[frame].image.image, surface_.overlayDepthAttachments[frame].image,
                  surface_.overlaySceneDepth[frame].image.image},
                 {surface_.opaqueColor[frame].view, surface_.overlayDepthViews[frame], surface_.overlaySceneDepth[frame].view}});
        surface_.snapshotMultisampling = std::make_unique<SceneMultisampling>(
            *device_.rhi, *device_.allocator, context.renderExtent, context.depthFormat, reflection_.surfaceFormat,
            reflection_.surfaceFormat == VK_FORMAT_R32G32B32A32_SFLOAT ? SceneSecondaryResolve::MinimumDepthSample
                                                                      : SceneSecondaryResolve::Minimum,
            static_cast<std::uint32_t>(mesh::kMaxFramesInFlight), std::move(destinations), bindings_.shaderDirectory, true,
            context.rasterizationSamples, context.maxFramesInFlight == mesh::kMaxFramesInFlight
                ? context.snapshotAttachments.lock() : nullptr, std::move(previous));
    }
}

void CharacterSceneRenderer::releaseSnapshotAttachments() {
    surface_.staticDraws.invalidate();
    for (std::size_t i = 0; i < mesh::kMaxFramesInFlight; ++i) {
        if (outline_.maskFramebuffers[i]) device_.rhi->destroyFramebuffer(outline_.maskFramebuffers[i]);
        outline_.maskFramebuffers[i] = VK_NULL_HANDLE;
        auto& mask = outline_.masks[i];
        if (mask.view) device_.rhi->destroyImageView(mask.view);
        device_.allocator->destroyImage(mask.image);
        mask = {};
        if (surface_.overlayDepthFramebuffers[i]) device_.rhi->destroyFramebuffer(surface_.overlayDepthFramebuffers[i]);
        surface_.overlayDepthFramebuffers[i] = VK_NULL_HANDLE;
        if (surface_.overlayDepthViews[i]) device_.rhi->destroyImageView(surface_.overlayDepthViews[i]);
        surface_.overlayDepthViews[i] = VK_NULL_HANDLE;
        device_.allocator->destroyImage(surface_.overlayDepthAttachments[i]);
        auto& color = surface_.opaqueColor[i];
        if (color.view) device_.rhi->destroyImageView(color.view);
        device_.allocator->destroyImage(color.image);
        color = {};
        auto& t = surface_.overlaySceneDepth[i];
        if (t.view) device_.rhi->destroyImageView(t.view);
        if (t.sampler) device_.rhi->destroySampler(t.sampler);
        device_.allocator->destroyImage(t.image);
        t = {};
        for (auto* sp : {&surface_.singlePassNormal[i], &surface_.singlePassSsrResponse[i], &surface_.singlePassSsrAmbient[i]}) {
            if (sp->view) device_.rhi->destroyImageView(sp->view);
            if (sp->sampler) device_.rhi->destroySampler(sp->sampler);
            device_.allocator->destroyImage(sp->image);
            *sp = {};
        }
    }
}

void CharacterSceneRenderer::createOpaqueSsrResolveDescriptors() {
    destroyOpaqueSsrResolveDescriptors();
    const std::vector<rhi::DescriptorBindingDesc> bindings{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
        {5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
    };
    surface_.opaqueSsrResolveLayout = device_.rhi->createDescriptorSetLayout(bindings);
    const auto frameCount = static_cast<std::uint32_t>(mesh::kMaxFramesInFlight);
    rhi::DescriptorPoolDesc pool{};
    pool.sizes = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, frameCount * 5U},
                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, frameCount}};
    pool.maxSets = frameCount;
    surface_.opaqueSsrResolvePool = device_.rhi->createDescriptorPool(pool);
    const auto sets = device_.rhi->allocateDescriptorSets(surface_.opaqueSsrResolvePool, surface_.opaqueSsrResolveLayout, frameCount);
    for (std::size_t frame = 0; frame < mesh::kMaxFramesInFlight; ++frame)
        surface_.opaqueSsrResolveSets[frame] = sets.at(frame);
}

void CharacterSceneRenderer::writeOpaqueSsrResolveDescriptors() {
    if (!surface_.singlePassOpaquePrepared) return;
    for (std::size_t frame = 0; frame < mesh::kMaxFramesInFlight; ++frame) {
        if (!surface_.opaqueSsrResolveSets[frame]) continue;
        const VkSampler sampler = surface_.overlaySceneDepth[frame].sampler;
        device_.rhi->writeDescriptorImage({surface_.opaqueSsrResolveSets[frame], 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    surface_.opaqueColor[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        device_.rhi->writeDescriptorImage({surface_.opaqueSsrResolveSets[frame], 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    surface_.overlayDepthViews[frame], sampler,
                                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
        device_.rhi->writeDescriptorImage({surface_.opaqueSsrResolveSets[frame], 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    surface_.singlePassNormal[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        device_.rhi->writeDescriptorImage({surface_.opaqueSsrResolveSets[frame], 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    surface_.singlePassSsrResponse[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        device_.rhi->writeDescriptorImage({surface_.opaqueSsrResolveSets[frame], 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    surface_.singlePassSsrAmbient[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        const VkImageView reflView = (screenReflectionPrepared() && reflection_.descriptorPublished[frame])
                                         ? screenReflectionOutput(static_cast<unsigned>(frame)).view
                                         : reflection_.fallbackView;
        const VkImageLayout reflLayout = (screenReflectionPrepared() && reflection_.descriptorPublished[frame])
                                             ? screenReflectionOutput(static_cast<unsigned>(frame)).layout
                                             : VK_IMAGE_LAYOUT_GENERAL;
        device_.rhi->writeDescriptorImage({surface_.opaqueSsrResolveSets[frame], 5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, reflView,
                                    VK_NULL_HANDLE, reflLayout});
    }
}

void CharacterSceneRenderer::destroyOpaqueSsrResolveDescriptors() noexcept {
    if (!device_.rhi) return;
    surface_.opaqueSsrResolveSets.fill(VK_NULL_HANDLE);
    if (surface_.opaqueSsrResolvePool) {
        device_.rhi->destroyDescriptorPool(surface_.opaqueSsrResolvePool);
        surface_.opaqueSsrResolvePool = VK_NULL_HANDLE;
    }
    if (surface_.opaqueSsrResolveLayout) {
        device_.rhi->destroyDescriptorSetLayout(surface_.opaqueSsrResolveLayout);
        surface_.opaqueSsrResolveLayout = VK_NULL_HANDLE;
    }
}

void CharacterSceneRenderer::recordSinglePassOpaqueResolve(const RenderContext& context,
                                                           const SceneInstanceSnapshot& snapshot,
                                                           rhi::ICommandRecorder& commands,
                                                           SceneSubmissionCounters* counters) {
    if (!bindings_.graphics.view().resolve || !surface_.opaqueSsrResolveSets[snapshot.frameIndex]) return;
    commands.bindPipeline(bindings_.graphics.view().resolve);
    commands.bindDescriptorSet(bindings_.graphics.view().resolveLayout, surface_.opaqueSsrResolveSets[snapshot.frameIndex]);
    const std::uint32_t ssrEnabled =
        (screenReflectionPrepared() && reflection_.active[snapshot.frameIndex]) ? 1U : 0U;
    commands.pushConstants(bindings_.graphics.view().resolveLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, &ssrEnabled,
                           sizeof(ssrEnabled));
    commands.draw(3);
    if (counters) {
        ++counters->pipelineBinds;
        ++counters->descriptorSetBinds;
        ++counters->pushConstantUpdates;
        ++counters->drawCalls;
    }
    if (bindings_.bindlessTextures) {
        commands.bindDescriptorSet(bindings_.graphics.view().layout, bindings_.descriptors.sets()[context.currentFrame]);
        if (counters) ++counters->descriptorSetBinds;
    }
}

void CharacterSceneRenderer::destroyOverlayDepth() {
    reflection_.planar.reset();
    reflection_.planarIndex.reset();
    reflection_.planarView.reset();
    reflection_.planarSources.reset(view_.scene, {});
    destroyShadowHistory();
    surface_.referencePass.reset();
    if (surface_.referenceObjectIdFallbackView) device_.rhi->destroyImageView(surface_.referenceObjectIdFallbackView);
    surface_.referenceObjectIdFallbackView = VK_NULL_HANDLE;
    device_.allocator->destroyImage(surface_.referenceObjectIdFallback);
    surface_.radianceSelection.reset();
    skin_.occlusion.reset();
    skin_.conservativeClipMatrices.clear();
    destroyOpaqueSsrResolveDescriptors();
    destroyScreenReflectionResources();
    surface_.snapshotMultisampling.reset();
    releaseSnapshotAttachments();
    surface_.surfaceRadiance.reset();
    surface_.opaqueRadiance.reset();
    surface_.opaqueRadianceActive = false;
    surface_.singlePassOpaquePrepared = false;
    surface_.singlePassOpaqueActive = false;
    if (surface_.overlayDepthPass) device_.rhi->destroyRenderPass(surface_.overlayDepthPass);
    surface_.overlayDepthPass = VK_NULL_HANDLE;
    if (outline_.maskPass) device_.rhi->destroyRenderPass(outline_.maskPass);
    outline_.maskPass = VK_NULL_HANDLE;
}

} // namespace azurerender
