#include "render/features/strands/StrandDraw.hpp"

#include <cstring>

namespace azurerender::strands {
namespace {
constexpr unsigned maxSegments = 8;
constexpr auto radianceFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr auto opticalFormat = VK_FORMAT_R16G16_SFLOAT;
constexpr auto depthRead = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
constexpr auto sampled = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto colorWrite = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
}

StrandDraw::StrandDraw(const RenderDeviceContext& device, const RenderViewContext& view, VkPipelineLayout layout)
    : gpu_(*device.rhi), extent_(view.renderExtent), layout_(layout),
      indices_(*device.allocator, 6 * maxSegments * sizeof(unsigned), true, VK_BUFFER_USAGE_INDEX_BUFFER_BIT),
      sampler_(gpu_, VK_FILTER_NEAREST),
      textures_(gpu_, {{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT},
                       {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT}},
                device.maxFramesInFlight, {VK_SHADER_STAGE_FRAGMENT_BIT, sizeof(float)}),
      composite_(device, view, "fullscreen_triangle.vert", "strand_resolve.frag", textures_.layout(), false) {
    const VkExtent3D size{extent_.width, extent_.height, 1};
    FeatureTextureBatch targets(gpu_);
    const FeatureTextureUsage usage{textureUse::colorWrite, textureUse::fragmentRead};
    targets.add(radiance_, VK_IMAGE_VIEW_TYPE_2D, size, radianceFormat, 1, 1, usage);
    targets.add(weights_, VK_IMAGE_VIEW_TYPE_2D, size, opticalFormat, 1, 1, usage);
    targets.commit();
    for (unsigned slot = 0; slot < device.maxFramesInFlight; ++slot) {
        textures_.sampled(slot, 0, radiance_->binding(), sampler_);
        textures_.sampled(slot, 1, weights_->binding(), sampler_);
    }
    auto* output = static_cast<unsigned*>(indices_.value().mapped);
    for (unsigned i = 0; i < maxSegments; ++i)
        for (auto offset : {0U, 1U, 2U, 2U, 1U, 3U}) *output++ = 2 * i + offset;
    device.allocator->flush(indices_.value(), 0, indices_.value().size);

    rhi::RenderPassDesc pass;
    pass.attachments = {{radianceFormat, colorWrite, sampled}, {opticalFormat, colorWrite, sampled},
                        {view.depthFormat, depthRead, depthRead, false, true, true, true}};
    pass.depthAttachment = 2;
    pass.depthReadOnly = true;
    const auto path = view.shaderDirectory + "/strand_ribbon.";
    rhi::ScopedShaderModule vs(gpu_, readBinaryFile(path + "vert.spv"));
    rhi::ScopedShaderModule fs(gpu_, readBinaryFile(path + "frag.spv"));
    pass_ = gpu_.createRenderPass(pass);
    try {
        rhi::GraphicsPipelineDesc desc;
        desc.vertexShader = vs.get();
        desc.fragmentShader = fs.get();
        desc.renderPass = pass_;
        desc.layout = layout_;
        desc.colorAttachmentCount = 2;
        desc.depthTest = true;
        desc.depthWrite = false;
        desc.cullMode = VK_CULL_MODE_NONE;
        // The shader writes zero alpha to both attachments. ONE, ONE_MINUS_SRC_ALPHA
        // is therefore additive in RGB, without requiring independent MRT blends.
        desc.alphaBlend = desc.premultipliedAlpha = true;
        pipeline_ = gpu_.createGraphicsPipeline(desc);
    } catch (...) {
        gpu_.destroyRenderPass(pass_);
        throw;
    }
}

StrandDraw::~StrandDraw() {
    for (const auto& pair : frames_) gpu_.destroyFramebuffer(pair.second);
    gpu_.destroyPipeline(pipeline_);
    gpu_.destroyRenderPass(pass_);
}

void StrandDraw::schedule(RenderGraph& graph, const SceneGraphResources& scene, unsigned slot,
                          std::vector<RibbonBatch> batches) {
    if (batches.empty()) return;
    const auto depth = graph.imageView(scene.depth);
    if (!depth) throw std::runtime_error("Strand OIT requires a single-sample scene depth attachment");
    auto& frame = frames_[depth];
    if (!frame)
        frame = gpu_.createFramebuffer({pass_, {radiance_->view(), weights_->view(), depth}, extent_.width, extent_.height});
    const auto radiance = radiance_->import(graph, "strands.radiance");
    const auto weights = weights_->import(graph, "strands.optical-depth");
    rhi::RenderPassBeginDesc begin{pass_, frame, extent_, {}};
    begin.clearValues.resize(2);
    const auto ribbons = graph.addGraphicsPass("strands.ribbons", std::move(begin), [this, batches](auto& cmd) {
        cmd.setViewport(static_cast<float>(extent_.width), static_cast<float>(extent_.height));
        cmd.setScissor(extent_);
        cmd.bindPipeline(pipeline_);
        cmd.bindIndexBuffer(indices_.value().buffer, 0);
        for (const auto& batch : batches) {
            cmd.bindDescriptorSet(layout_, batch.set);
            cmd.drawIndexed(6 * batch.segments, 0, batch.count);
        }
    });
    graph.attachment(ribbons, radiance.resource, RenderGraphUsage::ColorAttachment, sampled, true);
    graph.attachment(ribbons, weights.resource, RenderGraphUsage::ColorAttachment, sampled, true);
    graph.attachment(ribbons, scene.depth, RenderGraphUsage::DepthReadAttachment, depthRead);
    graph.use(ribbons, indices_.import(graph, "strands.indices", true), RenderGraphUsage::IndexBuffer, false);
    for (const auto& batch : batches)
        for (auto buffer : {batch.roots, batch.anchors, batch.dynamics, batch.frame})
            graph.use(ribbons, buffer, RenderGraphUsage::VertexStorage, false);
    const auto resolve = composite_.schedule(graph, scene, extent_, "strands.resolve", textures_.set(slot), 1.F);
    graph.use(resolve, radiance.resource, RenderGraphUsage::Sampled, false);
    graph.use(resolve, weights.resource, RenderGraphUsage::Sampled, false);
}
} // namespace azurerender::strands
