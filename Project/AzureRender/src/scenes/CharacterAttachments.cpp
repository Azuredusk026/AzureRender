#include "scenes/CharacterSceneRenderer.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/DepthBarrierAspects.hpp"
#include "render/ReferenceFmaShader.hpp"
#include "render/SceneReferenceObjectVisibility.hpp"
#include "resources/BinaryFile.hpp"
#include "scenes/CharacterProgramOptions.hpp"
#include "scenes/CharacterViewFogFeature.hpp"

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
    occlusion_.configure(*rhi_, *allocator_,
                         {static_cast<unsigned>(kMaxFramesInFlight), context.renderExtent,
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
            singlePassOpaqueActive_};
}

bool CharacterSceneRenderer::mainDepthSplitActive(const RenderContext& context) const {
    return !localPass_ && occlusion_.prepared(context.currentFrame) &&
           occlusion_.active(context.currentFrame, occlusionAttachments(context));
}

VkFormat CharacterSceneRenderer::snapshotSurfaceFormat(const RenderContext& context) const {
    const auto surfaceUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const auto needsScreenNormal = [](const LoadedAsset& mesh) {
        return std::any_of(mesh.materials.begin(), mesh.materials.end(), [](const AssetMaterial& material) {
            return material.nprDiffuse.screenLightingNormal;
        });
    };
    const bool screenNormals = std::any_of(sceneMeshes_.begin(), sceneMeshes_.end(), needsScreenNormal);
    const bool requested =
        screenNormals || (context.renderSettings && context.renderSettings->screenSpaceReflection.enabled);
    const bool multisample = context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT;
    const bool fits = !multisample || std::uint64_t(context.renderExtent.width) * context.renderExtent.height *
                                              (context.depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ? 32U : 28U) *
                                              context.rasterizationSamples * kMaxFramesInFlight <=
                                          SceneMultisampling::kMaximumBytes;
    const auto supported = rhi_->imageSampleCounts(VK_FORMAT_R32G32B32A32_SFLOAT, surfaceUsage);
    const bool available = requested && fits && (supported & context.rasterizationSamples) &&
                           rhi_->supportsSampledImage(VK_FORMAT_R32G32B32A32_SFLOAT, false);
    if (screenNormals && !available)
        throw std::runtime_error("Screen surface normal snapshot exceeds format, sample or memory capabilities");
    return available ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R32_SFLOAT;
}

void CharacterSceneRenderer::createOverlayDepth(const RenderContext& context) {
    configureOcclusionExtent(context);
    rasterizationSamples_ = context.rasterizationSamples;
    reflectionSurfaceFormat_ = snapshotSurfaceFormat(context);
    outlineMaskViewExtent_ = context.renderExtent;
    outlineMaskMaxDimension_ = context.descriptorLimits.maxImageDimension2D;
    rhi::RenderPassDesc maskPass;
    maskPass.attachments = {{VK_FORMAT_R8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false}};
    maskPass.attachments[0].samples = context.rasterizationSamples;
    maskPass.externalReadDependency = true;
    outlineMaskPass_ = rhi_->createRenderPass(maskPass);
    initializeShadowHistory(context);
    if (surfaceRadianceCapable_ && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        SurfaceRadianceCache::supported(*rhi_, context.renderExtent, static_cast<unsigned>(kMaxFramesInFlight)))
        try {
            surfaceRadiance_ = std::make_unique<SurfaceRadianceCache>(
                *rhi_, context.renderExtent, static_cast<unsigned>(kMaxFramesInFlight),
                SurfaceRadianceCache::kMaximumBytes, kSurfaceRadianceDiagnostics, kSurfaceRadianceFrameSelection,
                kSurfaceRadianceFrameSelection ? 65536U : 0U,
                (kSurfaceRadianceFrameSelection && kSurfaceRadianceDiagnostics) ? 16U : 0U);
        } catch (const std::exception& error) {
            RuntimeDiagnostics::instance().info("render", std::string("Surface radiance allocation fallback: ") +
                                                              error.what());
        }
    singlePassOpaquePrepared_ = false;
    singlePassOpaqueActive_ = false;
    singlePassNormalFormat_ = context.normalFormat;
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
        outlineProjectionEnabled_ && std::any_of(sceneMeshes_.begin(), sceneMeshes_.end(), needsIndependentDepth);
    if (!separateShellDepth && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT && !surfaceRadiance_ &&
        context.depthTestEnabled && context.normalFormat != VK_FORMAT_UNDEFINED &&
        (context.descriptorLimits.maxColorAttachments == 0 ||
         context.descriptorLimits.maxColorAttachments >= 5) &&
        rhi_->supportsSampledImage(context.normalFormat, false) &&
        rhi_->supportsSampledImage(VK_FORMAT_R16G16B16A16_SFLOAT, false)) {
        singlePassOpaquePrepared_ = true;
    }
    rhi::RenderPassDesc pass;
    pass.attachments = {{context.sceneColorFormat, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false},
                        {reflectionSurfaceFormat_, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false},
                        {context.depthFormat, VK_IMAGE_LAYOUT_UNDEFINED,
                         VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, true, true, true}};
    if (surfaceRadiance_)
        for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
            pass.attachments.push_back({SurfaceRadianceCache::format(kind), VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
    else if (singlePassOpaquePrepared_) {
        pass.attachments.push_back({singlePassNormalFormat_, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
        pass.attachments.push_back({VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
        pass.attachments.push_back({VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, true, true, false});
    }
    pass.depthAttachment = 2;
    pass.externalReadDependency = true;
    overlayDepthPass_ = rhi_->createRenderPass(pass);
    createSnapshotAttachments(context);
    if (surfaceRadiance_ && kSurfaceRadianceFrameSelection) {
        radianceSelection_.initialize(*rhi_, *allocator_, *surfaceRadiance_,
                                      static_cast<unsigned>(kMaxFramesInFlight), context.renderExtent,
                                      context.depthFormat, context.scenePassDescription.get(), shaderDirectory_);
    }
    planarIndex_ = PlanarReflectionView::select(scene_);
    planarSources_.reset(scene_, planarIndex_);
    if (planarIndex_) {
        const auto& plane = *scene_.nodes[*planarIndex_].renderComponents->get<scene::PlanarReflector>();
        planar_ = std::make_unique<PlanarReflectionGpu>(*rhi_, kMaxFramesInFlight, context.renderExtent,
                                                        context.depthFormat, plane);
        const auto extent = planar_->extent();
        RuntimeDiagnostics::instance().info("render", "Planar reflection target: " +
                                           std::to_string(extent.width) + "x" + std::to_string(extent.height));
    }
    createScreenReflectionResources(context);
    if (singlePassOpaquePrepared_) {
        createOpaqueSsrResolveDescriptors();
        writeOpaqueSsrResolveDescriptors();
    }
    const auto slots = static_cast<unsigned>(kMaxFramesInFlight);
    const auto range = context.descriptorLimits.maxStorageBufferRange;
    if (!singlePassOpaquePrepared_ && opaqueRadianceCapable_ && screenReflectionPrepared() &&
        computeSkinningEnabled_ && context.rasterizationSamples == VK_SAMPLE_COUNT_1_BIT &&
        OpaqueRadianceCache::fits(context.renderExtent, slots, range)) {
        try {
            opaqueRadiance_ = std::make_unique<OpaqueRadianceCache>(
                *rhi_, context.renderExtent, slots, range,
                readBinaryFile(shaderDirectory_ + "/shadow_history_clear.comp.spv"));
        } catch (const std::exception& error) {
            RuntimeDiagnostics::instance().info("render",
                                                std::string("Opaque radiance storage fallback: ") + error.what());
        }
    }
    if (objectShadowPrepared_) {
        constexpr auto format = VK_FORMAT_R32_UINT;
        referenceObjectIdFallback_ =
            allocator_->createImage2D(1, 1, format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        referenceObjectIdFallbackView_ =
            rhi_->createImageView(referenceObjectIdFallback_.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        rhi_->executeOneShot([image = referenceObjectIdFallback_.image](rhi::ICommandRecorder& commands) {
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
        const bool stencil = std::any_of(sceneMeshes_.begin(), sceneMeshes_.end(), [](const auto& mesh) {
            return SceneReferenceDepthPass::usesStencil(mesh);
        });
        referencePass_.initialize(*rhi_, demand,
                                  {context.renderExtent, static_cast<unsigned>(kMaxFramesInFlight), stencil,
                                   shaderDirectory_, context.referenceObjectVisibilityNumerics});
    }
}

void CharacterSceneRenderer::createSnapshotAttachments(const RenderContext& context,
                                                        SceneMultisampling::SourcePassLease previous) {
    for (std::size_t frame = 0; frame < kMaxFramesInFlight; ++frame) {
        auto& color = opaqueSceneColor_[frame];
        color.image = allocator_->createImage2D(context.renderExtent.width, context.renderExtent.height,
                                                context.sceneColorFormat,
                                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        color.view =
            rhi_->createImageView(color.image.image, context.sceneColorFormat, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        auto& target = overlaySceneDepth_[frame];
        target.image = allocator_->createImage2D(
            context.renderExtent.width, context.renderExtent.height, reflectionSurfaceFormat_,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        target.view =
            rhi_->createImageView(target.image.image, reflectionSurfaceFormat_, VK_IMAGE_ASPECT_COLOR_BIT, 1);
        rhi::SamplerDesc sampler;
        sampler.filter = VK_FILTER_NEAREST;
        sampler.addressU = sampler.addressV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        target.sampler = rhi_->createSampler(sampler);
        auto& depth = overlayDepthAttachments_[frame];
        const VkImageUsageFlags depthUsage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                                             (singlePassOpaquePrepared_ ? VK_IMAGE_USAGE_SAMPLED_BIT : 0U);
        depth = allocator_->createImage2D(context.renderExtent.width, context.renderExtent.height,
                                          context.depthFormat, depthUsage);
        overlayDepthViews_[frame] =
            rhi_->createImageView(depth.image, context.depthFormat, VK_IMAGE_ASPECT_DEPTH_BIT, 1);
        std::vector<VkImageView> attachments{color.view, target.view, overlayDepthViews_[frame]};
        if (surfaceRadiance_)
            for (unsigned kind = 0; kind < SurfaceRadianceCache::kAttachments; ++kind)
                attachments.push_back(surfaceRadiance_->texture(static_cast<unsigned>(frame), kind).view);
        else if (singlePassOpaquePrepared_) {
            const auto createTarget = [&](GpuTexture& out, VkFormat format) {
                out.image =
                    allocator_->createImage2D(context.renderExtent.width, context.renderExtent.height, format,
                                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
                out.view = rhi_->createImageView(out.image.image, format, VK_IMAGE_ASPECT_COLOR_BIT, 1);
            };
            createTarget(singlePassNormal_[frame], singlePassNormalFormat_);
            createTarget(singlePassSsrResponse_[frame], VK_FORMAT_R16G16B16A16_SFLOAT);
            createTarget(singlePassSsrAmbient_[frame], VK_FORMAT_R16G16B16A16_SFLOAT);
            attachments.push_back(singlePassNormal_[frame].view);
            attachments.push_back(singlePassSsrResponse_[frame].view);
            attachments.push_back(singlePassSsrAmbient_[frame].view);
        }
        overlayDepthFramebuffers_[frame] = rhi_->createFramebuffer(
            {overlayDepthPass_, attachments, context.renderExtent.width, context.renderExtent.height});
    }
    if (context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT) {
        std::vector<SceneMultisampleDestination> destinations;
        for (unsigned frame = 0; frame < kMaxFramesInFlight; ++frame)
            destinations.push_back(
                {{opaqueSceneColor_[frame].image.image, overlayDepthAttachments_[frame].image,
                  overlaySceneDepth_[frame].image.image},
                 {opaqueSceneColor_[frame].view, overlayDepthViews_[frame], overlaySceneDepth_[frame].view}});
        snapshotMultisampling_ = std::make_unique<SceneMultisampling>(
            *rhi_, *allocator_, context.renderExtent, context.depthFormat, reflectionSurfaceFormat_,
            reflectionSurfaceFormat_ == VK_FORMAT_R32G32B32A32_SFLOAT ? SceneSecondaryResolve::MinimumDepthSample
                                                                      : SceneSecondaryResolve::Minimum,
            static_cast<std::uint32_t>(kMaxFramesInFlight), std::move(destinations), shaderDirectory_, true,
            context.rasterizationSamples, context.maxFramesInFlight == kMaxFramesInFlight
                ? context.snapshotAttachments.lock() : nullptr, std::move(previous));
    }
}

void CharacterSceneRenderer::releaseSnapshotAttachments() {
    staticDraws_.invalidate();
    for (std::size_t i = 0; i < kMaxFramesInFlight; ++i) {
        if (outlineMaskFramebuffers_[i]) rhi_->destroyFramebuffer(outlineMaskFramebuffers_[i]);
        outlineMaskFramebuffers_[i] = VK_NULL_HANDLE;
        auto& mask = outlineMasks_[i];
        if (mask.view) rhi_->destroyImageView(mask.view);
        allocator_->destroyImage(mask.image);
        mask = {};
        if (overlayDepthFramebuffers_[i]) rhi_->destroyFramebuffer(overlayDepthFramebuffers_[i]);
        overlayDepthFramebuffers_[i] = VK_NULL_HANDLE;
        if (overlayDepthViews_[i]) rhi_->destroyImageView(overlayDepthViews_[i]);
        overlayDepthViews_[i] = VK_NULL_HANDLE;
        allocator_->destroyImage(overlayDepthAttachments_[i]);
        auto& color = opaqueSceneColor_[i];
        if (color.view) rhi_->destroyImageView(color.view);
        allocator_->destroyImage(color.image);
        color = {};
        auto& t = overlaySceneDepth_[i];
        if (t.view) rhi_->destroyImageView(t.view);
        if (t.sampler) rhi_->destroySampler(t.sampler);
        allocator_->destroyImage(t.image);
        t = {};
        for (auto* sp : {&singlePassNormal_[i], &singlePassSsrResponse_[i], &singlePassSsrAmbient_[i]}) {
            if (sp->view) rhi_->destroyImageView(sp->view);
            if (sp->sampler) rhi_->destroySampler(sp->sampler);
            allocator_->destroyImage(sp->image);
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
    opaqueSsrResolveLayout_ = rhi_->createDescriptorSetLayout(bindings);
    const auto frameCount = static_cast<std::uint32_t>(kMaxFramesInFlight);
    rhi::DescriptorPoolDesc pool{};
    pool.sizes = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, frameCount * 5U},
                  {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, frameCount}};
    pool.maxSets = frameCount;
    opaqueSsrResolvePool_ = rhi_->createDescriptorPool(pool);
    const auto sets = rhi_->allocateDescriptorSets(opaqueSsrResolvePool_, opaqueSsrResolveLayout_, frameCount);
    for (std::size_t frame = 0; frame < kMaxFramesInFlight; ++frame)
        opaqueSsrResolveSets_[frame] = sets.at(frame);
}

void CharacterSceneRenderer::writeOpaqueSsrResolveDescriptors() {
    if (!singlePassOpaquePrepared_) return;
    for (std::size_t frame = 0; frame < kMaxFramesInFlight; ++frame) {
        if (!opaqueSsrResolveSets_[frame]) continue;
        const VkSampler sampler = overlaySceneDepth_[frame].sampler;
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame], 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    opaqueSceneColor_[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame], 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    overlayDepthViews_[frame], sampler,
                                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame], 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    singlePassNormal_[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame], 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    singlePassSsrResponse_[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame], 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                    singlePassSsrAmbient_[frame].view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
        const VkImageView reflView = (screenReflectionPrepared() && reflectionDescriptorPublished_[frame])
                                         ? screenReflectionOutput(static_cast<unsigned>(frame)).view
                                         : reflectionFallbackView_;
        const VkImageLayout reflLayout = (screenReflectionPrepared() && reflectionDescriptorPublished_[frame])
                                             ? screenReflectionOutput(static_cast<unsigned>(frame)).layout
                                             : VK_IMAGE_LAYOUT_GENERAL;
        rhi_->writeDescriptorImage({opaqueSsrResolveSets_[frame], 5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, reflView,
                                    VK_NULL_HANDLE, reflLayout});
    }
}

void CharacterSceneRenderer::destroyOpaqueSsrResolveDescriptors() noexcept {
    if (!rhi_) return;
    opaqueSsrResolveSets_.fill(VK_NULL_HANDLE);
    if (opaqueSsrResolvePool_) {
        rhi_->destroyDescriptorPool(opaqueSsrResolvePool_);
        opaqueSsrResolvePool_ = VK_NULL_HANDLE;
    }
    if (opaqueSsrResolveLayout_) {
        rhi_->destroyDescriptorSetLayout(opaqueSsrResolveLayout_);
        opaqueSsrResolveLayout_ = VK_NULL_HANDLE;
    }
}

void CharacterSceneRenderer::recordSinglePassOpaqueResolve(const RenderContext& context,
                                                           const SceneInstanceSnapshot& snapshot,
                                                           rhi::ICommandRecorder& commands,
                                                           SceneSubmissionCounters* counters) {
    if (!graphics_.view().resolve || !opaqueSsrResolveSets_[snapshot.frameIndex]) return;
    commands.bindPipeline(graphics_.view().resolve);
    commands.bindDescriptorSet(graphics_.view().resolveLayout, opaqueSsrResolveSets_[snapshot.frameIndex]);
    const std::uint32_t ssrEnabled =
        (screenReflectionPrepared() && reflectionActive_[snapshot.frameIndex]) ? 1U : 0U;
    commands.pushConstants(graphics_.view().resolveLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, &ssrEnabled,
                           sizeof(ssrEnabled));
    commands.draw(3);
    if (counters) {
        ++counters->pipelineBinds;
        ++counters->descriptorSetBinds;
        ++counters->pushConstantUpdates;
        ++counters->drawCalls;
    }
    if (bindlessTextures_) {
        commands.bindDescriptorSet(graphics_.view().layout, sceneBindings_.sets()[context.currentFrame]);
        if (counters) ++counters->descriptorSetBinds;
    }
}

void CharacterSceneRenderer::destroyOverlayDepth() {
    planar_.reset();
    planarIndex_.reset();
    planarView_.reset();
    planarSources_.reset(scene_, {});
    destroyShadowHistory();
    referencePass_.reset();
    if (referenceObjectIdFallbackView_) rhi_->destroyImageView(referenceObjectIdFallbackView_);
    referenceObjectIdFallbackView_ = VK_NULL_HANDLE;
    allocator_->destroyImage(referenceObjectIdFallback_);
    radianceSelection_.reset();
    occlusion_.reset();
    conservativeClipMatrices_.clear();
    destroyOpaqueSsrResolveDescriptors();
    destroyScreenReflectionResources();
    snapshotMultisampling_.reset();
    releaseSnapshotAttachments();
    surfaceRadiance_.reset();
    opaqueRadiance_.reset();
    opaqueRadianceActive_ = false;
    singlePassOpaquePrepared_ = false;
    singlePassOpaqueActive_ = false;
    if (overlayDepthPass_) rhi_->destroyRenderPass(overlayDepthPass_);
    overlayDepthPass_ = VK_NULL_HANDLE;
    if (outlineMaskPass_) rhi_->destroyRenderPass(outlineMaskPass_);
    outlineMaskPass_ = VK_NULL_HANDLE;
}

} // namespace azurerender
