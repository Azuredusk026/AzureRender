#include "render/scene_passes/SceneDescriptorWriter.hpp"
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
        maskBegin.renderPass = renderer_.outline_.maskPass;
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
    std::vector<bool> visible(skin_.sceneInstances.size(), false);
    for (const auto &span : skin_.visibleSpansByMeshKey)
        for (std::uint32_t index = span.firstInstance; index < span.end(); ++index)
            visible[index] = true;
    for (const auto &instance : skin_.sceneInstances) {
        if (!visible[instance.sourceIndex])
            continue;
        const auto &mesh = inventory_.meshes.at(instance.meshKey);
        bool needed = false;
        for (const auto &primitive : mesh.primitives) {
            const auto &material = mesh.materials[primitive.materialIndex];
            if (material.alphaMode == AssetAlphaMode::Blend ||
                material.materialClass == AssetMaterialClass::Overlay || material.showcasePlatform > .5F)
                continue;
            if (!material.outlineSurface.maskInstanceInterior)
                continue;
            const bool explicitOutline = (material.materialFeatures & MaterialFeatureSilhouetteOutline) != 0;
            if ((view_.settings->sceneLightingEnabled || !view_.settings->silhouetteOutlineEnabled) &&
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
    auto layout = makeOutlineMaskLayout(skin_.sceneInstances.size(), masked, outline_.maskViewExtent.width,
                                        outline_.maskViewExtent.height, outline_.maskMaxDimension,
                                        128ULL * 1024 * 1024 / view_.rasterizationSamples);
    // Multisample shader descriptors always receive a matching image type.
    if (!layout.width && view_.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT)
        layout.width = layout.height = 1;
    auto &mask = outline_.masks[view_.currentFrame];
    if (mask.image.width != layout.width || mask.image.height != layout.height) {
        // updateFrame runs only after this frame slot's fence has retired.
        if (reflection_.motion.enabled())
            reflection_.motion.encoder().invalidateBindings(static_cast<std::uint32_t>(view_.currentFrame));
        if (outline_.maskFramebuffers[view_.currentFrame])
            device_.rhi->destroyFramebuffer(outline_.maskFramebuffers[view_.currentFrame]);
        outline_.maskFramebuffers[view_.currentFrame] = VK_NULL_HANDLE;
        if (mask.view)
            device_.rhi->destroyImageView(mask.view);
        device_.allocator->destroyImage(mask.image);
        mask = {};
        if (layout.width) {
            VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            image.imageType = VK_IMAGE_TYPE_2D;
            image.extent = {layout.width, layout.height, 1};
            image.format = VK_FORMAT_R8_UNORM;
            image.mipLevels = image.arrayLayers = 1;
            image.samples = view_.rasterizationSamples;
            image.tiling = VK_IMAGE_TILING_OPTIMAL;
            image.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            mask.image = device_.allocator->createImage(image, false);
            mask.view =
                device_.rhi->createImageView(mask.image.image, VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT, 1);
            outline_.maskFramebuffers[view_.currentFrame] =
                device_.rhi->createFramebuffer({outline_.maskPass, {mask.view}, layout.width, layout.height});
            RuntimeDiagnostics::instance().info(
                "render",
                "Outline mask allocated: frame=" + std::to_string(view_.currentFrame) +
                    ", instances=" + std::to_string(masked.size()) + ", bytes=" +
                    std::to_string(std::uint64_t{layout.width} * layout.height * view_.rasterizationSamples));
        }
    }
    const auto &fallback = inventory_.materials.fallback();
    const auto view = mask.view ? mask.view : fallback.view;
    const auto sampler = mask.view ? surface_.overlaySceneDepth[view_.currentFrame].sampler : fallback.sampler;
    SceneDescriptorWriter::updateOutline(*device_.rhi, bindings_.descriptors, view_.currentFrame, {view, sampler});
    buffers.outlineMaskImage = mask.image.image;
    buffers.outlineMaskFramebuffer = outline_.maskFramebuffers[view_.currentFrame];
    buffers.outlineMaskExtent = {layout.width, layout.height};
    buffers.outlineMaskTiles = layout.instanceTiles;
}

void CharacterSceneRenderer::recordOutlineMask(const RenderContext &context,
                                               const SceneInstanceSnapshot &snapshot,
                                               rhi::ICommandRecorder &commands) {
    if (bindings_.bindlessTextures)
        commands.bindDescriptorSet(bindings_.graphics.view().layout, bindings_.descriptors.sets()[context.currentFrame]);
    const auto columns = snapshot.buffers.outlineMaskExtent.width / context.renderExtent.width;
    for (const auto &span : snapshot.visibleSpans) {
        const auto key = span.meshKey;
        const auto &mesh = inventory_.meshes.at(key);
        const auto &range = inventory_.materials.range(key);
        const auto textureBase = range.textureBase;
        const auto materialBase = range.first;
        commands.bindVertexBuffer(snapshot.buffers.vertices.at(key), 0);
        commands.bindIndexBuffer(snapshot.buffers.indices.at(key), 0);
        for (std::uint32_t instance = span.firstInstance; instance < span.end(); ++instance) {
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
                        commands.bindPipeline(bindings_.sampling.materialUvPipeline(
                            m, m.coverageTexture.present ? bindings_.graphics.view().outline.maskCoverage[m.doubleSided ? 2
                                                                                         : mirrored    ? 1
                                                                                                       : 0]
                               : m.doubleSided           ? bindings_.graphics.view().outline.maskDoubleSided
                               : mirrored                ? bindings_.graphics.view().outline.maskMirrored
                                                         : bindings_.graphics.view().outline.mask));
                        const auto set = bindings_.bindlessTextures ? context.currentFrame
                                                           : context.currentFrame * totalMaterialCount() +
                                                                 materialBase + primitive.materialIndex;
                        if (!bindings_.bindlessTextures)
                            commands.bindDescriptorSet(bindings_.graphics.view().layout, bindings_.descriptors.sets()[set]);
                        const auto material = materialFrame().push(m, materialBase + primitive.materialIndex);
                        mesh::MorphPushConstants morph{};
                        morph.weights = snapshot.settings.morphWeights;
                        morph.gizmoTransform =
                            primitiveGizmoTransform(snapshot.gizmo, &primitive - mesh.primitives.data());
                        morph.textureBaseIndex = textureBase + primitive.materialIndex * mesh::kMaterialTextureSlots;
                        commands.pushConstants(bindings_.graphics.view().layout,
                                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                                               &material, sizeof(material));
                        commands.pushConstants(bindings_.graphics.view().layout,
                                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                               sizeof(material), &morph, sizeof(morph));
                        commands.drawIndexed(primitive.indexCount, primitive.firstIndex, 1, instance);
                    });
            }
        }
    }
}

} // namespace azurerender
