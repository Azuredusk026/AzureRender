#include "render/features/screen_effects/ScreenComposition.hpp"

#include <stdexcept>

namespace azurerender {
namespace {
using Usage = RenderGraphUsage;
using Id = RenderGraph::ResourceId;

Id importColor(RenderGraph& graph, std::string name, VkImage image, VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED) {
    rhi::ImageBarrierDesc state{};
    state.image = image;
    state.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    state.newLayout = layout;
    if (layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        state.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        state.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    } else if (layout != VK_IMAGE_LAYOUT_UNDEFINED) {
        state.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        state.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    }
    return graph.importImage(std::move(name), state);
}

void copyColor(RenderGraph& graph, std::string name, Id from, Id to, VkExtent2D extent) {
    const auto copy = graph.addCommandPass(std::move(name),
        [src = graph.image(from), dst = graph.image(to), extent](rhi::ICommandRecorder& commands) {
            commands.copyColorImage(src, dst, extent);
        });
    graph.use(copy, from, Usage::TransferSrc, false);
    graph.use(copy, to, Usage::TransferDst, true);
}

void finishOutput(RenderGraph& graph, const ScreenOutput& surface, Id output, Id target, bool captured) {
    const auto ui = graph.addPass("editor-ui", surface.interfacePass);
    if (target != output) graph.use(ui, target, Usage::Sampled, false);
    graph.write(ui, output);

    const auto capture = graph.addCommandPass("capture",
        [pool = surface.timestamps, buffer = surface.readback, source = surface.image,
         extent = surface.extent](rhi::ICommandRecorder& commands) {
            if (pool) commands.writeTimestamp(pool, 3, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
            if (buffer) commands.copyImageToBuffer(source, buffer, extent);
        });
    if (surface.readback) graph.use(capture, output, Usage::TransferSrc, false);
    else graph.read(capture, output);
    if (surface.present && (surface.readback || (captured && output == target))) {
        const auto present = graph.addPass("present");
        graph.use(present, output, Usage::Present, false);
        graph.dependsOn(present, capture);
    }
}
} // namespace

void ScreenComposition::schedule(RenderGraph& graph, const ScreenOutput& surface) const {
    const auto output = importColor(graph, "output", surface.image, surface.layout);
    const auto target = surface.viewport ? importColor(graph, "viewport-display-color", surface.viewport) : output;
    const auto layout = surface.viewport ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : surface.layout;
    const auto pass = [&](std::string name, const ScreenLayer& base, const std::vector<ScreenLayer>& layers,
                          const ScreenDraw& hud) {
        if (!base.draw) throw std::logic_error("Screen composition requires a base layer");
        const auto id = graph.addCommandPass(std::move(name),
            [desc = surface.display, draw = base.draw, layers, hud](rhi::ICommandRecorder& commands) {
                commands.beginFullExtentPass(desc);
                draw(commands);
                for (const auto& layer : layers) layer.draw(commands);
                if (hud) hud(commands);
                commands.endRenderPass();
            });
        for (auto sample : base.samples) graph.use(id, sample, Usage::Sampled, false);
        for (const auto& layer : layers)
            for (auto sample : layer.samples) graph.use(id, sample, Usage::Sampled, false);
        graph.attachment(id, target, Usage::ColorAttachment, layout);
    };

    const auto extent = surface.display.extent;
    const bool capture = history.action == FrameHoldAction::Capture;
    const bool replay = history.action == FrameHoldAction::Replay;
    if (replay && !history.initialized) throw std::logic_error("Unsubmitted frame hold cannot be replayed");
    Id held = UINT32_MAX;
    if (capture || replay)
        held = importColor(graph, "held-scene-color", history.image,
                           history.initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED);
    if (replay) {
        pass("post-process-hud", {history.replay, {held}}, {}, {});
    } else {
        auto base = display;
        std::string previous = "display-color";
        for (const auto& filter : filters) {
            pass("post-process-" + previous, base, {}, {});
            const auto source = importColor(graph, filter.name + "-screen-source", filter.source);
            copyColor(graph, "post-process-" + filter.name + "-source", target, source, extent);
            const auto reuse = graph.addPass("post-process-" + filter.name + "-target");
            graph.use(reuse, target, Usage::ColorAttachment, true);
            base = {filter.draw, {source}};
            previous = filter.name;
        }
        pass("post-process-hud", base, overlays, capture ? ScreenDraw{} : surface.hud);
        if (capture) {
            copyColor(graph, "hold-scene-color", target, held, extent);
            const auto ready = graph.addPass("held-scene-color-ready");
            graph.use(ready, held, Usage::Sampled, false);
        }
    }
    finishOutput(graph, surface, output, target, capture);
}
} // namespace azurerender
