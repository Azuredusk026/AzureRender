#pragma once

#include "render/FrameHold.hpp"
#include "render/RenderGraph.hpp"

#include <functional>
#include <optional>

namespace azurerender {

using ScreenDraw = std::function<void(rhi::ICommandRecorder&)>;

// The viewport can be an intermediate target presented by an outer interface.
// Its extent is independent of the destination used by screenshots.
struct ScreenOutput {
    VkImage image{};
    VkExtent2D extent{};
    VkImageLayout layout{};
    VkImage viewport{};
    rhi::RenderPassBeginDesc display{};
    bool present = false;
    VkBuffer readback{};
    VkQueryPool timestamps{};
    ScreenDraw hud;
    std::function<void()> interfacePass;
};

struct ScreenLayer {
    ScreenDraw draw;
    std::vector<RenderGraph::ResourceId> samples;
};

// Each filter consumes a private copy of the preceding display-color pass.
// Overlays share the last render pass and never sample their destination.
struct ScreenFilter {
    std::string name;
    VkImage source;
    ScreenDraw draw;
};

struct ScreenHistory {
    FrameHoldAction action = FrameHoldAction::Live;
    VkImage image{};
    bool initialized = false;
    ScreenDraw replay;
};

struct ScreenComposition {
    ScreenLayer display;
    std::vector<ScreenFilter> filters;
    std::vector<ScreenLayer> overlays;
    ScreenHistory history;

    void schedule(RenderGraph&, const ScreenOutput&) const;
};
} // namespace azurerender
