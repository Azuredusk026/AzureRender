#include "scenes/CharacterSceneRenderer.hpp"
#include "scenes/CharacterRecordingTransform.hpp"
#include "render/OutlineMaskLayout.hpp"
#include "render/PrimitiveOpacity.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
using namespace azurerender::internal;

namespace azurerender {
void CharacterOutlineFeature::declarePasses(RenderGraph &graph, const SceneGraphResources &,
                                            const RenderContext &, RenderGraphBlackboard &board) {
    const auto &geometry = board.require(characterGeometry);
    const auto frozenContext = geometry.context;
    const auto frozenInstances = geometry.instances;
    std::optional<RenderGraph::ResourceId> outlineMaskResource;
    if (frozenInstances->buffers.outlineMaskImage) {
        rhi::ImageBarrierDesc maskInitial{};
        maskInitial.image = frozenInstances->buffers.outlineMaskImage;
        outlineMaskResource = graph.importImage("character-outline-mask", maskInitial);
        rhi::RenderPassBeginDesc maskBegin{};
        maskBegin.renderPass = renderer_.outlineMaskPass_;
        maskBegin.framebuffer = frozenInstances->buffers.outlineMaskFramebuffer;
        maskBegin.extent = frozenInstances->buffers.outlineMaskExtent;
        maskBegin.clearValues = {VkClearValue{}};
        const auto maskPass = graph.addGraphicsPass(
            "character-outline-mask", maskBegin,
            [&renderer = renderer_, frozenContext, frozenInstances](rhi::ICommandRecorder &commands) {
                renderer.recordOutlineMask(*frozenContext, *frozenInstances, commands);
            });
        graph.attachment(maskPass, *outlineMaskResource, RenderGraphUsage::ColorAttachment,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        geometry.use(graph, maskPass, false);
    }
    board.publish(characterOutline, outlineMaskResource);
}

void CharacterSceneRenderer::prepareOutlineMaskResources(const std::vector<std::vector<float>> &opacities,
                                                         RecordingBufferSet &buffers) {
    std::vector<std::uint32_t> masked;
    std::vector<bool> visible(sceneInstances_.size(), false);
    for (const auto &span : visibleSpansByMeshKey_)
        for (std::uint32_t index = span[1]; index < span[1] + span[2]; ++index)
            visible[index] = true;
    for (const auto &instance : sceneInstances_) {
        if (!visible[instance.sourceIndex])
            continue;
        const auto &mesh = instance.meshKey == 0 ? asset_ : additionalResources_[instance.meshKey - 1]->asset;
        bool needed = false;
        for (const auto &primitive : mesh.primitives) {
            const auto &material = mesh.materials[primitive.materialIndex];
            if (material.alphaMode == AssetAlphaMode::Blend ||
                material.materialClass == AssetMaterialClass::Overlay || material.showcasePlatform > .5F)
                continue;
            if (!material.outlineSurface.maskInstanceInterior)
                continue;
            const bool explicitOutline = (material.materialFeatures & MaterialFeatureSilhouetteOutline) != 0;
            if ((renderSettings_->sceneLightingEnabled || !renderSettings_->silhouetteOutlineEnabled) &&
                !explicitOutline)
                continue;
            forEachPrimitiveOpacityRun(opacities, primitive.nodeIndex, instance.sourceIndex, 1,
                                       [&](const PrimitiveOpacityRun &run) {
                                           needed |= run.opacity > 0 && (explicitOutline || run.opacity < 1);
                                       });
        }
        if (needed)
            masked.push_back(instance.sourceIndex);
    }
    auto layout = makeOutlineMaskLayout(sceneInstances_.size(), masked, outlineMaskViewExtent_.width,
                                        outlineMaskViewExtent_.height, outlineMaskMaxDimension_,
                                        128ULL * 1024 * 1024 / rasterizationSamples_);
    // Multisample shader descriptors always receive a matching image type.
    if (!layout.width && rasterizationSamples_ == VK_SAMPLE_COUNT_4_BIT)
        layout.width = layout.height = 1;
    auto &mask = outlineMasks_[currentFrame_];
    if (mask.image.width != layout.width || mask.image.height != layout.height) {
        // updateFrame runs only after this frame slot's fence has retired.
        if (motionPass_)
            motionPass_->invalidateBindings(static_cast<std::uint32_t>(currentFrame_));
        if (outlineMaskFramebuffers_[currentFrame_])
            rhi_->destroyFramebuffer(outlineMaskFramebuffers_[currentFrame_]);
        outlineMaskFramebuffers_[currentFrame_] = VK_NULL_HANDLE;
        if (mask.view)
            rhi_->destroyImageView(mask.view);
        allocator_->destroyImage(mask.image);
        mask = {};
        if (layout.width) {
            VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            image.imageType = VK_IMAGE_TYPE_2D;
            image.extent = {layout.width, layout.height, 1};
            image.format = VK_FORMAT_R8_UNORM;
            image.mipLevels = image.arrayLayers = 1;
            image.samples = rasterizationSamples_;
            image.tiling = VK_IMAGE_TILING_OPTIMAL;
            image.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            mask.image = allocator_->createImage(image, false);
            mask.view =
                rhi_->createImageView(mask.image.image, VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 1);
            outlineMaskFramebuffers_[currentFrame_] =
                rhi_->createFramebuffer({outlineMaskPass_, {mask.view}, layout.width, layout.height});
            RuntimeDiagnostics::instance().info(
                "render",
                "Outline mask allocated: frame=" + std::to_string(currentFrame_) +
                    ", instances=" + std::to_string(masked.size()) + ", bytes=" +
                    std::to_string(std::uint64_t{layout.width} * layout.height * rasterizationSamples_));
        }
    }
    const auto &fallback = gpuMaterials_[0].baseColor;
    const auto view = mask.view ? mask.view : fallback.view;
    const auto sampler = mask.view ? overlaySceneDepth_[currentFrame_].sampler : fallback.sampler;
    const auto first = bindlessTextures_ ? currentFrame_ : currentFrame_ * totalMaterialCount();
    const auto count = bindlessTextures_ ? 1 : totalMaterialCount();
    for (std::size_t index = 0; index < count; ++index)
        rhi_->writeDescriptorImage({descriptorSets_[first + index], 26,
                                    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, view, sampler,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
    buffers.outlineMaskImage = mask.image.image;
    buffers.outlineMaskFramebuffer = outlineMaskFramebuffers_[currentFrame_];
    buffers.outlineMaskExtent = {layout.width, layout.height};
    buffers.outlineMaskTiles = layout.instanceTiles;
}

void CharacterSceneRenderer::recordOutlineMask(const RenderContext &context,
                                               const SceneInstanceSnapshot &snapshot,
                                               rhi::ICommandRecorder &commands) {
    if (bindlessTextures_)
        commands.bindDescriptorSet(pipelineLayout_, descriptorSets_[context.currentFrame]);
    const auto columns = snapshot.buffers.outlineMaskExtent.width / context.renderExtent.width;
    for (const auto &span : snapshot.visibleSpans) {
        const auto key = span[0];
        const auto &mesh = key == 0 ? asset_ : additionalResources_[key - 1]->asset;
        const auto textureBase = key == 0 ? kSharedTextureSlots : additionalResources_[key - 1]->textureBase;
        const auto materialBase = key == 0 ? 0 : additionalResources_[key - 1]->globalMaterialBase;
        commands.bindVertexBuffer(snapshot.buffers.vertices.at(key), 0);
        commands.bindIndexBuffer(snapshot.buffers.indices.at(key), 0);
        for (std::uint32_t instance = span[1]; instance < span[1] + span[2]; ++instance) {
            const auto tile = snapshot.buffers.outlineMaskTiles.at(instance);
            if (tile == std::numeric_limits<std::uint32_t>::max())
                continue;
            const VkOffset2D offset{static_cast<std::int32_t>((tile % columns) * context.renderExtent.width),
                                    static_cast<std::int32_t>((tile / columns) * context.renderExtent.height)};
            commands.setViewport(static_cast<float>(context.renderExtent.width),
                                 static_cast<float>(context.renderExtent.height), static_cast<float>(offset.x),
                                 static_cast<float>(offset.y));
            commands.setScissor(context.renderExtent, offset);
            for (const auto &primitive : mesh.primitives) {
                const auto &m = mesh.materials[primitive.materialIndex];
                if (m.alphaMode == AssetAlphaMode::Blend || m.materialClass == AssetMaterialClass::Overlay ||
                    m.showcasePlatform > .5F)
                    continue;
                forEachPrimitiveOpacityRun(
                    snapshot.nodeWorldOpacities, primitive.nodeIndex, instance, 1,
                    [&](const PrimitiveOpacityRun &run) {
                        if (run.opacity == 0)
                            return;
                        const bool mirrored =
                            primitiveMirroredTransform(snapshot.instances.at(instance).model, snapshot.gizmo,
                                                       &primitive - mesh.primitives.data());
                        commands.bindPipeline(materialUvPipeline(
                            m, m.coverageTexture.present ? outlineMaskCoveragePipelines_[m.doubleSided ? 2
                                                                                         : mirrored    ? 1
                                                                                                       : 0]
                               : m.doubleSided           ? outlineMaskDoubleSidedPipeline_
                               : mirrored                ? outlineMaskMirroredPipeline_
                                                         : outlineMaskPipeline_));
                        const auto set = bindlessTextures_ ? context.currentFrame
                                                           : context.currentFrame * totalMaterialCount() +
                                                                 materialBase + primitive.materialIndex;
                        if (!bindlessTextures_)
                            commands.bindDescriptorSet(pipelineLayout_, descriptorSets_[set]);
                        MaterialPushConstants material{
                            m.alphaCutoff,
                            static_cast<std::uint32_t>(m.alphaMode),
                            m.emissiveStrength,
                            m.showcasePlatform,
                            m.aoColor,
                            m.lamShadowColor,
                            m.materialClass == AssetMaterialClass::Hair ? m.hairViewParameters : m.matcapColor,
                            m.hairParameters,
                            m.styleParameters,
                            m.featureParameters,
                            static_cast<unsigned>(m.materialClass),
                            materialFeaturesForFrame(m),
                            m.materialProfileVersion,
                            static_cast<std::uint32_t>((materialBase + primitive.materialIndex) << 1U)};
                        MorphPushConstants morph{};
                        morph.weights = snapshot.settings.morphWeights;
                        morph.gizmoTransform =
                            primitiveGizmoTransform(snapshot.gizmo, &primitive - mesh.primitives.data());
                        morph.textureBaseIndex = textureBase + primitive.materialIndex * kMaterialTextureSlots;
                        commands.pushConstants(pipelineLayout_,
                                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                               &material, sizeof(material));
                        commands.pushConstants(pipelineLayout_,
                                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                               sizeof(material), &morph, sizeof(morph));
                        commands.drawIndexed(primitive.indexCount, primitive.firstIndex, 1, instance);
                    });
            }
        }
    }
}

} // namespace azurerender
