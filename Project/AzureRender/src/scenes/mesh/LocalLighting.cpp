#include "scenes/mesh/OutlineAndPostFeature.hpp"
#include "rhi/VulkanRhi.hpp"
#include "render/RenderSettings.hpp"
#include "resources/BinaryFile.hpp"
#include <algorithm>

namespace azurerender {
VkRenderPass OutlineAndPostFeature::createLocalPass(const RenderContext& context) {
    auto* backend = dynamic_cast<rhi::VulkanRhi*>(device_.rhi);
    if (!backend || !context.displayMaskEnabled || context.rasterizationSamples != VK_SAMPLE_COUNT_1_BIT)
        throw std::invalid_argument("NPR lighting requires a Vulkan single-sample material view with coverage");
    const auto shader = [&](const char* file) { return readBinaryFile(context.shaderDirectory + "/" + file); };
    const bool stencil = context.depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT ||
                         context.depthFormat == VK_FORMAT_D24_UNORM_S8_UINT ||
                         context.depthFormat == VK_FORMAT_D16_UNORM_S8_UINT;
    outline_.localPass = std::make_unique<rhi::VulkanLocalReadPass>(
        *backend, rhi::VulkanLocalReadPass::Setup{context.sceneColorFormat,
                                                  context.normalFormat,
                                                  context.depthFormat,
                                                  stencil,
                                                  context.localReadEnabled,
                                                  context.maxFramesInFlight,
                                                  context.graphicsQueueFamily,
                                                  shader("fullscreen_triangle.vert.spv"),
                                                  {shader("npr_light.frag.spv"), shader("npr_subpass.frag.spv"),
                                                   shader("npr_dynamic.frag.spv")}});
    return outline_.localPass->materialPass();
}

RenderGraph::PassId OutlineAndPostFeature::declareLocalLighting(RenderGraph& graph,
                                                                const SceneGraphResources& resources,
                                                                const RenderContext& context,
                                                                const std::vector<VkClearValue>& clear,
                                                                rhi::VulkanLocalReadPass::Draw draw,
                                                                rhi::VulkanLocalReadPass::Draw after) {
    const auto& settings = *context.renderSettings;
    rhi::VulkanLocalReadPass::Target target{
        context.renderExtent,    context.sceneColorImages,         context.sceneColorViews,
        context.sceneDepthImage, context.sceneDepthAttachmentView, {},
        context.currentFrame};
    if (clear.size() != target.clear.size()) throw std::logic_error("Missing material attachments");
    std::copy(clear.begin(), clear.end(), target.clear.begin());
    PassGroupMode mode;
    switch (settings.renderPath) {
    case RenderSettings::RenderPath::Traditional:
        mode = PassGroupMode::SeparatePasses;
        break;
    case RenderSettings::RenderPath::Subpasses:
        mode = PassGroupMode::SubpassGroup;
        break;
    case RenderSettings::RenderPath::DynamicRendering:
        mode = PassGroupMode::DynamicLocalReadGroup;
        break;
    default:
        throw std::invalid_argument("Unknown material lighting path");
    }
    auto* owner = outline_.localPass.get();
    auto recording = std::make_shared<rhi::VulkanLocalReadPass::Recording>();
    recording->target = target;
    recording->report = context.localReadReport;
    const std::array<float, 4> controls{settings.localLightStrength, static_cast<float>(settings.localLightView),
                                        settings.diffuseBandThreshold, settings.sceneLightingEnabled ? 1.F : 0.F};
    rhi::ImageBarrierDesc initial{};
    initial.image = owner->radiance(target);
    const auto radiance = graph.importImage("material-radiance", initial);
    const auto group = graph.addPassGroup("Material lighting", mode, context.localReadEnabled);
    const auto material =
        graph.addGroupPass(group, "character-material",
                           [owner, recording, draw = std::move(draw)](auto& commands, const auto& plan, auto) {
                               owner->recordMaterial(commands, *recording, plan.handoffs.front(), draw);
                           });
    const auto lighting =
        graph.addGroupPass(group, "character-local-lighting",
                           [owner, recording, controls, counters = context.submissionCounters,
                            after = std::move(after)](auto& commands, const auto& plan, auto) {
                               owner->recordLighting(commands, *recording, plan.handoffs.front(), controls);
                               if (counters) ++counters->drawCalls;
                               if (after) after(commands);
                           });
    const auto layout = mode == PassGroupMode::SeparatePasses ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                                              : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    for (const auto input : {radiance, resources.normal}) {
        // Dynamic rendering discards the private radiance attachment in its local-read layout.
        const bool staysLocal = input == radiance && mode == PassGroupMode::DynamicLocalReadGroup;
        graph.attachment(material, input, RenderGraphUsage::ColorAttachment,
                         staysLocal ? VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR : layout);
        graph.use(lighting, input, RenderGraphUsage::LocalReadInput, false);
    }
    graph.attachment(lighting, resources.color, RenderGraphUsage::ColorAttachment,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return material;
}

} // namespace azurerender
