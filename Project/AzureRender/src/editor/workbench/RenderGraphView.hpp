#pragma once

#include "render/graph/RenderGraphSnapshot.hpp"
#include "ui/NodeGraphCanvas.hpp"

namespace azurerender::graphview {

struct Filters {
    bool buffers = true, transients = true, barriers = true, groups = true;
};

// Projection preserves declaration IDs. Only executionOrder controls which passes ran.
bool visible(const RenderGraphSnapshot::Resource& resource, Filters filters);
ui::NodeGraphViewData project(const RenderGraphSnapshot& graph, const std::vector<float>& passMs, Filters filters);
ui::NodeGraphCanvasState initialCamera(const ui::NodeGraphViewData& data, ImVec2 logicalSize);

const char* passType(const RenderGraphSnapshot::Pass& pass);
const char* resourceType(RenderGraphSnapshot::Kind kind);
const char* groupMode(PassGroupMode mode);
const char* dependency(RenderGraphSnapshot::Dependency kind);
const char* synchronization(rhi::LocalReadSync sync);
std::string duration(float ms);
std::string stages(std::uint32_t mask);
std::string access(std::uint32_t mask);
std::string layoutName(VkImageLayout layout);

} // namespace azurerender::graphview
