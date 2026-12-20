#include "render/RenderViewService.hpp"
#include "support/VulkanComputeFixture.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

using namespace azurerender;
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Every sample in a pixel sees the same clear. A second edge filter after resolve
// changes the staircase, even when the sample count diagnostic looks correct.
class Steps final : public ISceneRenderer {
public:
    std::string_view name() const noexcept override { return "sampled-preview"; }
    SceneRendererCapabilities capabilities() const override {
        SceneRendererCapabilities result{true, true, {"Beauty"}};
        result.supportsMultisampleShading = true;
        return result;
    }
    void onLoad(const RenderContext&) override {}
    void onUnload(const RenderContext&) override {}
    void onSwapchainRecreate(const RenderContext&) override {}
    void updateFrame(const SceneFrameData&) override {}
    void recordScene(const RenderContext& context) override {
        rhi::RenderPassBeginDesc begin;
        begin.renderPass = context.sceneRenderPass;
        begin.framebuffer = context.sceneFramebuffer;
        begin.extent = context.renderExtent;
        begin.clearValues.resize(4);
        begin.clearValues[0].color.float32[3] = 1;
        begin.clearValues[1].depthStencil = {1, 0};
        begin.clearValues[3].color.float32[0] = 1;
        context.commands->beginRenderPass(begin);
        VkClearAttachment clear{};
        clear.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        clear.clearValue.color = {{1, 1, 1, 1}};
        for (std::uint32_t y = 0; y < begin.extent.height; ++y) {
            VkClearRect row{};
            row.rect.offset.y = static_cast<std::int32_t>(y);
            row.rect.extent = {4 + y * 3 / 4, 1};
            row.layerCount = 1;
            vkCmdClearAttachments(context.commandBuffer, 1, &clear, 1, &row);
        }
        context.commands->endRenderPass();
    }
};

using Bytes = std::vector<unsigned char>;
using Readback = std::array<Bytes,2>;

Readback render(test::VulkanComputeFixture& host, const char* shaders, VkFormat depth,
                bool stencil, bool allow, unsigned aa, unsigned requested, unsigned expected, bool edge = false) {
    RenderContext base;
    base.rhi = host.backend.get();
    base.allocator = &host.allocator;
    base.device = host.device;
    base.physicalDevice = host.physical;
    base.graphicsQueueFamily = host.family;
    base.descriptorLimits = host.properties.limits;
    base.maxFramesInFlight = 2;
    base.sceneColorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    base.depthFormat = depth;
    base.normalFormat = VK_FORMAT_R8G8B8A8_UNORM;
    base.shadowFormat = VK_FORMAT_D32_SFLOAT;
    base.shadowMapSize = 16;
    base.shaderDirectory = shaders;
    auto parent = std::make_shared<rhi::RenderPassDesc>();
    parent->depthAttachment = 0;
    parent->attachments = {{depth, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                            true, true, true}};
    parent->attachments[0].clearStencil = stencil;
    base.scenePassDescription = parent;
    RenderViewService service(base, [](const std::string&) { return std::make_unique<Steps>(); },
                              [&]{ test::vkRequire(vkDeviceWaitIdle(host.device), "preview completion"); });
    RenderViewDescriptor desc;
    desc.rendererId = "steps";
    desc.extent = {63, 39};
    desc.msaaSamples = requested;
    desc.multisampleStencil = allow;
    desc.settings.antiAliasing = aa;
    desc.settings.msaaEdgeFilter = edge;
    const auto handle = service.create(desc);
    Readback result;
    for (unsigned slot = 0; slot < 2; ++slot) {
        const auto serial = slot + 1;
        service.request(handle);
        RenderGraph graph;
        SceneFrameData frame;
        host.submit([&](rhi::ICommandRecorder& commands, VkCommandBuffer buffer) {
            base.commandBuffer = buffer;
            base.commands = &commands;
            base.currentFrame = slot;
            service.schedule(graph, frame, base, serial);
            std::string error;
            if (!graph.compile(error)) throw std::runtime_error(error);
            graph.execute(&commands);
        });
        require(service.submitted(serial), "Preview submission was rejected");
        service.complete(serial);
        const auto data = service.describe(handle);
        const auto fallback = data.at("multisampleFallback").get<std::string>();
        if (data.at("rasterizationSamples") != expected) throw std::runtime_error(data.dump());
        require(fallback.empty() == (aa != 4 || expected > 1), "Missing or unexpected MSAA fallback");
        result[slot] = service.readPixels(handle);
        require(result[slot].size() == 4 * 63 * 39 && result[slot][0] > result[slot][4 * 62] + 40,
                "Expected a high contrast staircase in the offscreen output");
        if (!slot) std::cout << "format=" << depth << " stencil=" << stencil << " requested=" << requested
                             << " actual=" << expected << " AA=" << aa << " fallback=" << fallback << '\n';
    }
    require(result[0] == result[1], "Preview changed between two source slots");
    service.release(handle);
    require(!host.errors.load() && !host.allocator.statistics().liveImages && !host.allocator.statistics().liveBuffers,
            "Preview validation or retirement failed");
    return result;
}

bool supports(rhi::IRhi& backend, VkFormat depth, VkSampleCountFlagBits count) {
    for (const auto format : {VK_FORMAT_R16G16B16A16_SFLOAT, depth, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8_UNORM}) {
        const auto usage = VK_IMAGE_USAGE_SAMPLED_BIT | (format == depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                                                       : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
        if (!(backend.imageSampleCounts(format, usage) & count) || !backend.supportsSampledImage(format, false)) return false;
    }
    return true;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("Expected shader directory");
    test::VulkanComputeFixture host(true, true, false, false, false, false, true);
    if (!host.backend->supportsSampleShading() || !host.properties.limits.standardSampleLocations) return 77;
    constexpr auto colorDepth = VK_FORMAT_D32_SFLOAT, packed = VK_FORMAT_D32_SFLOAT_S8_UINT;
    const auto reference = render(host, argv[1], colorDepth, false, false, 0, 4, 1);
    const auto filtered = render(host, argv[1], colorDepth, false, false, 1, 4, 1);
    require(reference != filtered, "The reference must distinguish edge filtering from direct resolve");
    unsigned checked = 0;
    for (const auto depth : {colorDepth, packed}) {
        const bool stencil = depth == packed;
        if (stencil && !supports(*host.backend, depth, VK_SAMPLE_COUNT_1_BIT)) continue;
        if (stencil)
            require(render(host, argv[1], depth, true, false, 4, 2, 1) == filtered, "Stencil fallback differs");
        for (const auto count : {VK_SAMPLE_COUNT_2_BIT, VK_SAMPLE_COUNT_4_BIT}) {
            const bool available = supports(*host.backend, depth, count);
            const unsigned actual = available ? static_cast<unsigned>(count) : 1u;
            require(render(host, argv[1], depth, stencil, true, 4, count, actual) == (available ? reference : filtered),
                    "A preview was filtered twice or lost its fallback");
            require(render(host, argv[1], depth, stencil, true, 4, count, actual, true) == filtered,
                    "Explicit filtering after a multisample resolve must match one edge pass");
            if (available) ++checked;
            if (stencil && count == VK_SAMPLE_COUNT_2_BIT)
                require(render(host, argv[1], depth, false, true, 4, count, actual) == (available ? reference : filtered),
                        "Physical stencil aspects must follow the image even without a stencil clear");
        }
    }
    if (!checked) return 77;
    std::cout << "preview sampling paths=" << checked << " slots=2 validation=0 resources=0\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
