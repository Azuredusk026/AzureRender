#pragma once

#include <imgui.h>

#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <vector>

namespace azurerender::ui {

using NodeGraphId = std::uint32_t;
inline constexpr NodeGraphId noGraphId = (std::numeric_limits<NodeGraphId>::max)();

enum class GraphTone { Accent, Violet, Amber, Rose, Neutral };
enum class GraphEdgeStyle { Explicit, RAW, WAR, WAW, Subpass, LocalRead };
enum class GraphFocus { None, FitAll, Selected, Search };
ImVec4 graphColor(GraphTone tone);

struct NodeGraphPort {
    NodeGraphId resource = noGraphId;
    std::string label;
};

struct NodeGraphNode {
    NodeGraphId id = noGraphId;
    std::string title, type, badge;
    GraphTone tone = GraphTone::Accent;
    std::vector<NodeGraphPort> inputs, outputs;
    ImVec4 tint{}; // Use the theme tone when no alpha is supplied.
};

struct NodeGraphGroup {
    NodeGraphId id = noGraphId;
    std::string label;
    GraphTone tone = GraphTone::Violet;
    std::vector<NodeGraphId> members; // Ordered node IDs, consecutive within this block.
};

struct NodeGraphEdge {
    NodeGraphId id = noGraphId, from = noGraphId, to = noGraphId, resource = noGraphId;
    GraphEdgeStyle style = GraphEdgeStyle::Explicit;
    bool feedback = false; // A return arc does not constrain the forward layout.
    NodeGraphId input = noGraphId; // Defaults to the resource for symmetric dataflow pins.
};

struct NodeGraphViewData {
    std::vector<NodeGraphNode> nodes;
    std::vector<NodeGraphGroup> groups;
    std::vector<NodeGraphEdge> edges;
};

struct NodeGraphCanvasState {
    float panX = 0, panY = 0, zoom = 1; // Center-relative translation in logical pixels.
    NodeGraphId selectedNode = noGraphId, selectedEdge = noGraphId, selectedResource = noGraphId;
    std::string search;
    GraphFocus focus = GraphFocus::FitAll;

    bool operator==(const NodeGraphCanvasState& other) const;
    bool operator!=(const NodeGraphCanvasState& other) const { return !(*this == other); }
};

struct NodeGraphRect {
    ImVec2 min, max;
};

struct NodeGraphWire {
    ImVec2 from, to;
    ImVec2 fromControl, toControl;
    bool pinReturn = false; // Control corners bound the two turns of a directed return.

    ImVec2 at(float t) const;
    NodeGraphRect bounds() const; // Conservative extent including both bends.
};

// Coordinates in logical pixels. Arrays preserve the corresponding input indices.
struct NodeGraphLayout {
    std::vector<NodeGraphRect> nodes, groups;
    std::vector<NodeGraphWire> edges;
    ImVec2 size;
};

// Optional proposals only. Owners validate against the document after drawing.
struct NodeGraphEditHooks {
    std::function<void(NodeGraphId node, ImVec2 delta)> move;
    std::function<void(NodeGraphId from, NodeGraphId output, NodeGraphId to, NodeGraphId input)> connect;
    std::function<void(NodeGraphId edge)> disconnect;
};

class NodeGraphCanvas final {
public:
    static constexpr float minZoom = 1.e-6F, maxZoom = 2.5F, maxPan = 1.e7F;

    // Pure DAG layout. Invalid IDs, conflicting groups and cycles throw invalid_argument.
    static NodeGraphLayout layout(const NodeGraphViewData& data);

    // Submit one ImGui item and return a proposed state. A zero dimension fills the region.
    static NodeGraphCanvasState draw(const char* id, const NodeGraphViewData& data,
                                     const NodeGraphCanvasState& state, ImVec2 size = {},
                                     const NodeGraphEditHooks& hooks = {});
};

} // namespace azurerender::ui
