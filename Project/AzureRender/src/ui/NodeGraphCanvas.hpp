#pragma once

#include <imgui.h>

#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace azurerender::ui {

using NodeGraphId = std::uint32_t;
inline constexpr NodeGraphId noGraphId = (std::numeric_limits<NodeGraphId>::max)();

enum class GraphTone { Accent, Violet, Amber, Rose, Neutral };
enum class GraphEdgeStyle { Explicit, RAW, WAR, WAW, Subpass, LocalRead };
enum class GraphFocus { None, FitAll, Selected, Search };
enum class GraphPortKind { Generic, Flow, Number, Color, UV };
enum class GraphPart { Node, Input, Output, Wire, Preview, Snap, Rejected, Marquee, Disconnect,
                       BackgroundContext, NodeContext, EdgeContext, DropLinkContext };
enum class GraphContext { None, Background, Node, Edge, DropLink };
const char* graphPartName(GraphPart part);
ImVec4 graphColor(GraphTone tone);

struct NodeGraphPort {
    NodeGraphId resource = noGraphId;
    std::string label;
    GraphPortKind kind = GraphPortKind::Generic;
    bool editable = true;
};

struct NodeGraphNode {
    NodeGraphId id = noGraphId;
    std::string title, type, badge;
    GraphTone tone = GraphTone::Accent;
    std::vector<NodeGraphPort> inputs, outputs;
    ImVec4 tint{}; // Use the theme tone when no alpha is supplied.
    std::optional<ImVec2> position; // Manual top-left in the owner's logical coordinate space.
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
    bool removable = true;
};

struct NodeGraphViewData {
    std::vector<NodeGraphNode> nodes;
    std::vector<NodeGraphGroup> groups;
    std::vector<NodeGraphEdge> edges;
};

// Transient, per-view capture. Never retain pointers into a frame's view model.
struct NodeGraphDrag {
    enum class Mode { Idle, Link, Marquee, Move, Context, Pan };
    Mode mode = Mode::Idle;
    NodeGraphId source = noGraphId, output = noGraphId;
    NodeGraphId target = noGraphId, input = noGraphId;
    ImVec2 start{};
    std::uint64_t revision = 0;
    bool moved = false, checkedInput = false;
    std::string rejection;
};

struct NodeGraphCanvasState {
    float panX = 0, panY = 0, zoom = 1; // Center-relative translation in logical pixels.
    NodeGraphId selectedNode = noGraphId, selectedEdge = noGraphId, selectedResource = noGraphId;
    std::string search;
    GraphFocus focus = GraphFocus::FitAll;
    std::vector<NodeGraphId> selection; // Multi-selection includes the primary node.
    NodeGraphDrag drag;
    NodeGraphId contextEdge = noGraphId;
    std::uint64_t contextRevision = 0;
    GraphContext contextKind = GraphContext::None;
    NodeGraphId contextNode = noGraphId;
    ImVec2 contextGraphPos{};
    NodeGraphId contextPort = noGraphId; // Output local to contextNode while DropLink is open.
    bool selected(NodeGraphId id) const;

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
    ImVec2 origin{}; // Manual positions can extend left or above the auto layout.
};

using NodeGraphPlacements = std::vector<std::pair<NodeGraphId, ImVec2>>;

// Optional proposals only. A drop or a group move produces one proposal.
// The owner revalidates the revision and commits via its own editing service.
struct NodeGraphEditHooks {
    std::function<void(NodeGraphId node, ImVec2 delta)> move;
    std::function<void(NodeGraphId from, NodeGraphId output, NodeGraphId to, NodeGraphId input)> connect;
    std::function<void(NodeGraphId edge)> disconnect;
    std::function<void(const std::vector<NodeGraphId>& edges)> disconnectMany;
    std::function<void(const NodeGraphPlacements& positions)> arrange;
    // Empty accepts. This check is also called while hovering, so it must be pure.
    std::function<std::string(NodeGraphId, NodeGraphId, NodeGraphId, NodeGraphId)> validate;
    std::uint64_t revision = 0;
    // Projected anchors for overlays and input replay. Pin IDs are local to a node.
    std::function<void(GraphPart, NodeGraphId, NodeGraphId, ImVec2)> observe;
    // Paged owners can resolve connections whose other endpoint is off-screen.
    std::function<void(NodeGraphId node, NodeGraphId pin, bool output)> disconnectPort;
    // Popup contents run every open frame. Positions use the same logical space as node.position.
    std::function<void(ImVec2 graphPos)> drawBackgroundContext;
    std::function<void(NodeGraphId nodeId)> drawNodeContext;
    std::function<void(const std::vector<NodeGraphId>& nodeIds)> removeNodes;
    std::string emptyHint; // Empty uses the localized default.
    // Optional popup contents for a wire released on empty space. The owner can use nodeCreateMenu
    // and commit creation + connection as one edit on selection. The canvas never calls connect
    // for this drop. Changing revision, removing the output or cancelling dismisses the popup.
    std::function<void(NodeGraphId fromNode, NodeGraphId fromOutput, ImVec2 graphPos)> drawDropLinkContext;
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
