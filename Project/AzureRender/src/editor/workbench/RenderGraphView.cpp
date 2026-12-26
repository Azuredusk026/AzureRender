#include "RenderGraphView.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace azurerender::graphview {
namespace {

using Graph = RenderGraphSnapshot;
using Tone = ui::GraphTone;
using Style = ui::GraphEdgeStyle;

Style edgeStyle(const Graph::Edge& edge, bool barriers) {
    if (edge.sync == rhi::LocalReadSync::SubpassDependency) return Style::Subpass;
    if (edge.sync == rhi::LocalReadSync::LocalReadByRegion) return Style::LocalRead;
    if (!barriers) return Style::Explicit;
    switch (edge.kind) {
    case Graph::Dependency::ReadAfterWrite: return Style::RAW;
    case Graph::Dependency::WriteAfterRead: return Style::WAR;
    case Graph::Dependency::WriteAfterWrite: return Style::WAW;
    default: return Style::Explicit;
    }
}

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

using Bit = std::pair<std::uint32_t, const char*>;

template<std::size_t N>
std::string maskLabel(std::uint32_t mask, const Bit (&names)[N]) {
    if (!mask) return "None";
    std::string result;
    for (const auto& [bit, name] : names) {
        if (!(mask & bit)) continue;
        if (!result.empty()) result += " + ";
        result += name;
        mask &= ~bit;
    }
    if (mask) result += (result.empty() ? "" : " + ") + hex(mask);
    return result;
}

} // namespace

bool visible(const Graph::Resource& resource, Filters filters) {
    return (filters.buffers || resource.kind != Graph::Kind::Buffer) && (filters.transients || !resource.transient);
}

ui::NodeGraphViewData project(const Graph& graph, const std::vector<float>& passMs, Filters filters) {
    ui::NodeGraphViewData view;
    view.nodes.reserve(graph.executionOrder.size());
    view.edges.reserve(graph.edges.size());
    std::vector<bool> active(graph.passes.size());
    const auto ports = [&](const std::vector<Graph::Id>& ids) {
        std::vector<ui::NodeGraphPort> result;
        result.reserve(ids.size());
        for (auto id : ids) {
            const auto& resource = graph.resources.at(id);
            if (visible(resource, filters)) result.push_back({id, resource.name});
        }
        // Keep image handoffs in view even on nodes with many imported mesh buffers.
        // The inspector retains the original declaration order.
        std::stable_partition(result.begin(), result.end(), [&](const auto& port) {
            return graph.resources[port.resource].kind == Graph::Kind::Image;
        });
        return result;
    };
    for (auto id : graph.executionOrder) {
        const auto& pass = graph.passes.at(id);
        active[id] = true;
        const auto tone = pass.requestedQueue == RenderGraphQueue::AsyncCompute ? Tone::Violet :
                          pass.graphics ? Tone::Accent : Tone::Amber;
        view.nodes.push_back({id, pass.name, passType(pass), duration(id < passMs.size() ? passMs[id] : -1.F),
                              tone, ports(pass.reads), ports(pass.writes)});
    }
    if (filters.groups) {
        for (const auto& group : graph.groups) {
            auto label = std::string(groupMode(group.mode));
            if (!group.handoffs.empty()) label += std::string("   /   ") + synchronization(group.handoffs.front().sync);
            label += "   /   " + group.name;
            const auto tone = group.mode == PassGroupMode::SeparatePasses ? Tone::Accent :
                              group.mode == PassGroupMode::SubpassGroup ? Tone::Violet : Tone::Amber;
            ui::NodeGraphGroup frame{group.id, std::move(label), tone, {}};
            for (auto id : group.members)
                if (active.at(id)) frame.members.push_back(id);
            if (!frame.members.empty()) view.groups.push_back(std::move(frame));
        }
    }
    for (Graph::Id id = 0; id < graph.edges.size(); ++id) {
        const auto& edge = graph.edges[id];
        if (!active.at(edge.from) || !active.at(edge.to)) continue;
        if (edge.resource && !visible(graph.resources.at(*edge.resource), filters)) continue;
        view.edges.push_back({id, edge.from, edge.to, edge.resource.value_or(ui::noGraphId),
                              edgeStyle(edge, filters.barriers)});
    }
    return view;
}

ui::NodeGraphCanvasState initialCamera(const ui::NodeGraphViewData& data, ImVec2 logicalSize) {
    ui::NodeGraphCanvasState state;
    const float width = logicalSize.x - 24, height = logicalSize.y - 24;
    if (data.nodes.empty() || width <= 0 || height <= 0) return state;
    const auto layout = ui::NodeGraphCanvas::layout(data);
    const float fit = std::min(width / layout.size.x, height / layout.size.y);
    if (fit >= .6F) return state;

    // Large graphs open at a readable scale. Keep the group's title and first rows
    // visible even when one member has more ports than fit vertically.
    const auto target = layout.groups.empty() ? layout.nodes[layout.nodes.size() / 2] : layout.groups.front();
    state.focus = ui::GraphFocus::None;
    state.zoom = std::clamp(width / (target.max.x - target.min.x + 80.F), .55F,
                            layout.groups.empty() ? .78F : 1.F);
    state.panX = -(target.min.x + target.max.x) * .5F * state.zoom;
    state.panY = -std::min((target.min.y + target.max.y) * .5F * state.zoom,
                           target.min.y * state.zoom + height * .5F);
    return state;
}

const char* passType(const Graph::Pass& pass) {
    if (pass.requestedQueue == RenderGraphQueue::AsyncCompute) return "AsyncCompute";
    return pass.graphics ? "Graphics" : "Command";
}

const char* resourceType(Graph::Kind kind) {
    return kind == Graph::Kind::Image ? "Image" : kind == Graph::Kind::Buffer ? "Buffer" : "Logical";
}

const char* groupMode(PassGroupMode mode) {
    switch (mode) {
    case PassGroupMode::SeparatePasses: return "Separate";
    case PassGroupMode::SubpassGroup: return "Subpass";
    case PassGroupMode::DynamicLocalReadGroup: return "DRLR";
    }
    return "Unknown group";
}

const char* dependency(Graph::Dependency kind) {
    switch (kind) {
    case Graph::Dependency::ReadAfterWrite: return "RAW  /  Read after write";
    case Graph::Dependency::WriteAfterRead: return "WAR  /  Write after read";
    case Graph::Dependency::WriteAfterWrite: return "WAW  /  Write after write";
    default: return "Explicit dependency";
    }
}

const char* synchronization(rhi::LocalReadSync sync) {
    switch (sync) {
    case rhi::LocalReadSync::ExternalBarrier: return "External barrier";
    case rhi::LocalReadSync::SubpassDependency: return "Subpass dependency";
    case rhi::LocalReadSync::LocalReadByRegion: return "Local read by region";
    }
    return "Unknown sync";
}

std::string duration(float ms) {
    if (!std::isfinite(ms) || ms < 0) return "-- ms";
    char text[64];
    std::snprintf(text, sizeof(text), "%.3f ms", ms);
    return text;
}

std::string stages(std::uint32_t mask) {
    static constexpr Bit names[] = {
        {VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, "Top"}, {VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, "Indirect"},
        {VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, "Vertex input"}, {VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, "Vertex"},
        {VK_PIPELINE_STAGE_TESSELLATION_CONTROL_SHADER_BIT, "Tessellation control"},
        {VK_PIPELINE_STAGE_TESSELLATION_EVALUATION_SHADER_BIT, "Tessellation evaluation"},
        {VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT, "Geometry"}, {VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, "Fragment"},
        {VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, "Early tests"}, {VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, "Late tests"},
        {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, "Color output"}, {VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, "Compute"},
        {VK_PIPELINE_STAGE_TRANSFER_BIT, "Transfer"}, {VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, "Bottom"},
        {VK_PIPELINE_STAGE_HOST_BIT, "Host"}, {VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, "Graphics"},
        {VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, "All commands"}
    };
    return maskLabel(mask, names);
}

std::string access(std::uint32_t mask) {
    static constexpr Bit names[] = {
        {VK_ACCESS_INDIRECT_COMMAND_READ_BIT, "Indirect read"}, {VK_ACCESS_INDEX_READ_BIT, "Index read"},
        {VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT, "Attribute read"}, {VK_ACCESS_UNIFORM_READ_BIT, "Uniform read"},
        {VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, "Input attachment read"}, {VK_ACCESS_SHADER_READ_BIT, "Shader read"},
        {VK_ACCESS_SHADER_WRITE_BIT, "Shader write"}, {VK_ACCESS_COLOR_ATTACHMENT_READ_BIT, "Color read"},
        {VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, "Color write"}, {VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT, "Depth/stencil read"},
        {VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, "Depth/stencil write"}, {VK_ACCESS_TRANSFER_READ_BIT, "Transfer read"},
        {VK_ACCESS_TRANSFER_WRITE_BIT, "Transfer write"}, {VK_ACCESS_HOST_READ_BIT, "Host read"},
        {VK_ACCESS_HOST_WRITE_BIT, "Host write"}, {VK_ACCESS_MEMORY_READ_BIT, "Memory read"},
        {VK_ACCESS_MEMORY_WRITE_BIT, "Memory write"}
    };
    return maskLabel(mask, names);
}

std::string layoutName(VkImageLayout layout) {
    switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED: return "Undefined";
    case VK_IMAGE_LAYOUT_GENERAL: return "General";
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL: return "Color attachment";
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL: return "Depth/stencil";
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL: return "Depth/stencil read";
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL: return "Shader read";
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: return "Transfer source";
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL: return "Transfer target";
    case VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR: return "Local read";
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR: return "Present";
    default: return hex(static_cast<std::uint32_t>(layout));
    }
}

} // namespace azurerender::graphview
