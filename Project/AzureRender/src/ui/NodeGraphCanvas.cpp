#include "NodeGraphCanvas.hpp"
#include "NodeGraphWires.hpp"
#include "localization/Localization.hpp"

#include "ThemeTokens.hpp"
#include "UiMetrics.hpp"
#include "UiScopes.hpp"

#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace azurerender::ui {

const char* graphPartName(GraphPart part) {
    switch (part) {
    case GraphPart::Node: return "node";
    case GraphPart::Input: return "in";
    case GraphPart::Output: return "out";
    case GraphPart::Wire: return "wire";
    case GraphPart::Preview: return "preview";
    case GraphPart::Snap: return "snap";
    case GraphPart::Rejected: return "rejected";
    case GraphPart::Marquee: return "marquee";
    case GraphPart::BackgroundContext: return "background-context";
    case GraphPart::NodeContext: return "node-context";
    case GraphPart::EdgeContext: return "edge-context";
    case GraphPart::DropLinkContext: return "drop-link-context";
    case GraphPart::Disconnect: return "unlink";
    }
    return "";
}

ImVec4 graphColor(GraphTone tone) {
    const auto theme = ThemeTokens::dark();
    switch (tone) {
    case GraphTone::Accent: return theme.accent;
    case GraphTone::Violet: return {theme.error.x * .78F, theme.accent.y * .83F, theme.accent.z, 1};
    case GraphTone::Amber: return theme.warning;
    case GraphTone::Rose: return theme.error;
    default: return theme.muted;
    }
}

bool NodeGraphCanvasState::operator==(const NodeGraphCanvasState& other) const {
    return panX == other.panX && panY == other.panY && zoom == other.zoom &&
           selectedNode == other.selectedNode && selectedEdge == other.selectedEdge &&
           selectedResource == other.selectedResource && search == other.search && focus == other.focus &&
           selection == other.selection && contextEdge == other.contextEdge && contextRevision == other.contextRevision &&
           contextKind == other.contextKind && contextNode == other.contextNode && contextPort == other.contextPort &&
           contextGraphPos.x == other.contextGraphPos.x && contextGraphPos.y == other.contextGraphPos.y &&
           drag.mode == other.drag.mode && drag.source == other.drag.source && drag.output == other.drag.output &&
           drag.start.x == other.drag.start.x && drag.start.y == other.drag.start.y && drag.moved == other.drag.moved &&
           drag.revision == other.drag.revision && drag.target == other.drag.target && drag.input == other.drag.input &&
           drag.checkedInput == other.drag.checkedInput && drag.rejection == other.drag.rejection;
}

bool NodeGraphCanvasState::selected(NodeGraphId id) const {
    return selectedNode == id || std::find(selection.begin(), selection.end(), id) != selection.end();
}

namespace {

constexpr float cardWidth = 238, header = 46, row = 21, bodyPadding = 6;
constexpr float blockGap = 74, laneGap = 28, memberGap = 44, inset = 14, groupHeader = 34;
constexpr auto missing = (std::numeric_limits<std::size_t>::max)();

ImVec2 center(NodeGraphRect r) { return {(r.min.x + r.max.x) * .5F, (r.min.y + r.max.y) * .5F}; }

float cardHeight(const NodeGraphNode& node) {
    return header + 2 * bodyPadding + row * static_cast<float>(std::max(node.inputs.size(), node.outputs.size()));
}

float portY(NodeGraphRect r, std::size_t index) {
    return r.min.y + header + bodyPadding + row * (.5F + static_cast<float>(index));
}

float anchor(NodeGraphRect rect, const std::vector<NodeGraphPort>& primary,
             const std::vector<NodeGraphPort>& opposite, NodeGraphId resource) {
    // A write can depend on another write or on a read. Align with that row even
    // when the logical port is on the other side of the card.
    if (resource != noGraphId)
        for (const auto* ports : {&primary, &opposite})
            for (std::size_t i = 0; i < ports->size(); ++i)
                if ((*ports)[i].resource == resource) return portY(rect, i);
    return rect.min.y + header * .5F; // Explicit control edges have no data port.
}

struct Block {
    std::size_t group = missing, layer = 0, incoming = 0;
    std::vector<std::size_t> members, successors;
    float width = 0, height = 0;
};

} // namespace

NodeGraphLayout NodeGraphCanvas::layout(const NodeGraphViewData& data) {
    std::unordered_map<NodeGraphId, std::size_t> indices;
    for (std::size_t n = 0; n < data.nodes.size(); ++n) {
        const auto id = data.nodes[n].id;
        if (id == noGraphId || !indices.emplace(id, n).second)
            throw std::invalid_argument("Node IDs must be unique and valid.");
    }
    const auto index = [&](NodeGraphId id) {
        const auto it = indices.find(id);
        if (it == indices.end()) throw std::invalid_argument("Unknown node in a group or connection.");
        return it->second;
    };

    // Contract each ordered group before ranking: no unrelated node can enter its frame.
    std::vector<Block> blocks(data.groups.size());
    std::vector<std::size_t> owner(data.nodes.size(), missing), memberOrder(data.nodes.size());
    std::unordered_set<NodeGraphId> groupIds, edgeIds;
    for (std::size_t g = 0; g < data.groups.size(); ++g) {
        const auto& group = data.groups[g];
        if (group.id == noGraphId || !groupIds.insert(group.id).second || group.members.empty())
            throw std::invalid_argument("Groups need a unique ID and at least one member.");
        auto& block = blocks[g];
        block.group = g;
        for (auto id : group.members) {
            const auto n = index(id);
            if (owner[n] != missing) throw std::invalid_argument("Repeated group membership.");
            owner[n] = g;
            memberOrder[n] = block.members.size();
            block.members.push_back(n);
        }
    }
    for (std::size_t n = 0; n < data.nodes.size(); ++n) {
        if (owner[n] != missing) continue;
        owner[n] = blocks.size();
        blocks.emplace_back().members.push_back(n);
    }
    float returnSpace = 0;
    for (const auto& edge : data.edges) {
        if (edge.id == noGraphId || !edgeIds.insert(edge.id).second)
            throw std::invalid_argument("Connection IDs must be unique and valid.");
        const auto a = index(edge.from), b = index(edge.to);
        if (edge.feedback) {
            returnSpace = wires::feedbackLift;
            continue;
        }
        if (owner[a] == owner[b]) {
            if (memberOrder[a] >= memberOrder[b])
                throw std::invalid_argument("A forward connection conflicts with member order.");
        } else {
            blocks[owner[a]].successors.push_back(owner[b]);
            ++blocks[owner[b]].incoming;
        }
    }

    std::vector<std::size_t> ready;
    for (std::size_t i = 0; i < blocks.size(); ++i)
        if (!blocks[i].incoming) ready.push_back(i);
    for (std::size_t i = 0; i < ready.size(); ++i) {
        const auto& block = blocks[ready[i]];
        for (const auto next : block.successors) {
            auto& target = blocks[next];
            target.layer = std::max(target.layer, block.layer + 1);
            if (--target.incoming == 0) ready.push_back(next);
        }
    }
    if (ready.size() != blocks.size()) throw std::invalid_argument("Forward connections contain a cycle.");

    // Stable declaration order is independent of hash order and of the edge enumeration.
    struct Layer {
        std::vector<std::size_t> blocks;
        float width = 0, height = 0;
    };
    std::vector<Layer> layers;
    NodeGraphLayout result;
    result.nodes.resize(data.nodes.size());
    result.groups.resize(data.groups.size());
    for (std::size_t n = 0; n < data.nodes.size(); ++n) {
        auto& block = blocks[owner[n]];
        if (block.members.front() != n) continue;
        if (block.layer >= layers.size()) layers.resize(block.layer + 1);
        auto& layer = layers[block.layer];
        block.width = static_cast<float>(block.members.size()) * (cardWidth + memberGap) - memberGap;
        for (const auto member : block.members)
            block.height = std::max(block.height, cardHeight(data.nodes[member]));
        if (block.group != missing) {
            block.width += 2 * inset;
            block.height += groupHeader + inset;
        }
        layer.width = std::max(layer.width, block.width);
        layer.height += (layer.blocks.empty() ? 0.F : laneGap) + block.height;
        layer.blocks.push_back(owner[n]);
        result.size.y = std::max(result.size.y, layer.height);
    }
    for (const auto& layer : layers) {
        const float left = result.size.x + (result.size.x == 0 ? 0.F : blockGap);
        float y = returnSpace + (result.size.y - layer.height) * .5F;
        for (const auto i : layer.blocks) {
            const auto& block = blocks[i];
            float x = left + (layer.width - block.width) * .5F, top = y;
            if (block.group != missing) {
                result.groups[block.group] = {{x, y}, {x + block.width, y + block.height}};
                x += inset;
                top += groupHeader;
            }
            for (const auto member : block.members) {
                result.nodes[member] = {{x, top}, {x + cardWidth, top + cardHeight(data.nodes[member])}};
                x += cardWidth + memberGap;
            }
            y += block.height + laneGap;
        }
        result.size.x = left + layer.width;
    }
    result.size.y += returnSpace;
    const bool manual = std::any_of(data.nodes.begin(), data.nodes.end(), [](const auto& n) {
        return n.position.has_value();
    });
    if (manual) {
        for (std::size_t i = 0; i < data.nodes.size(); ++i) {
            const auto& node = data.nodes[i];
            if (!node.position) continue;
            const auto p = *node.position;
            if (!(std::abs(p.x) <= maxPan && std::abs(p.y) <= maxPan))
                throw std::invalid_argument("Invalid node position.");
            result.nodes[i] = {p, {p.x + cardWidth, p.y + cardHeight(node)}};
        }
        for (std::size_t i = 0; i < data.groups.size(); ++i) {
            auto& box = result.groups[i];
            box = result.nodes[blocks[i].members.front()];
            for (auto n : blocks[i].members) {
                const auto r = result.nodes[n];
                box.min.x = std::min(box.min.x, r.min.x);
                box.min.y = std::min(box.min.y, r.min.y);
                box.max.x = std::max(box.max.x, r.max.x);
                box.max.y = std::max(box.max.y, r.max.y);
            }
            box = {{box.min.x - inset, box.min.y - groupHeader}, {box.max.x + inset, box.max.y + inset}};
        }
    }
    result.edges.reserve(data.edges.size());
    for (const auto& edge : data.edges) {
        const auto a = index(edge.from), b = index(edge.to);
        const auto src = result.nodes[a], dst = result.nodes[b];
        if (edge.feedback && !wires::pinPair(edge)) {
            result.edges.push_back({{src.max.x - inset, src.min.y}, {dst.min.x + inset, dst.min.y}});
        } else {
            const auto& from = data.nodes[a];
            const auto& to = data.nodes[b];
            result.edges.push_back({{src.max.x, anchor(src, from.outputs, from.inputs, edge.resource)},
                                    {dst.min.x, anchor(dst, to.inputs, to.outputs,
                                                       edge.input == noGraphId ? edge.resource : edge.input)}});
            result.edges.back().pinReturn = (edge.feedback || manual) && src.max.x >= dst.min.x;
        }
    }
    wires::route(result, data.edges, manual);
    return result;
}

namespace {

struct Camera {
    NodeGraphRect viewport;
    float dpi;
    ImVec2 origin;
    float scale;

    Camera(NodeGraphRect area, float density, const NodeGraphCanvasState& state)
        : viewport(area), dpi(density), origin(center(area)), scale(state.zoom * density) {
        origin.x += state.panX * dpi;
        origin.y += state.panY * dpi;
        // Parent scrolling clips pins and strokes, without shifting the projection.
        const auto* draw = ImGui::GetWindowDrawList();
        const auto a = draw->GetClipRectMin(), b = draw->GetClipRectMax();
        viewport.min = {std::max(area.min.x, a.x), std::max(area.min.y, a.y)};
        viewport.max = {std::min(area.max.x, b.x), std::min(area.max.y, b.y)};
    }

    ImVec2 point(ImVec2 p) const { return {origin.x + p.x * scale, origin.y + p.y * scale}; }
    ImVec2 unproject(ImVec2 p) const { return {(p.x - origin.x) / scale, (p.y - origin.y) / scale}; }
    NodeGraphRect rect(NodeGraphRect r) const { return {point(r.min), point(r.max)}; }
    NodeGraphWire project(const NodeGraphWire& wire) const {
        return {point(wire.from), point(wire.to), point(wire.fromControl), point(wire.toControl), wire.pinReturn};
    }
    bool visible(NodeGraphRect r) const {
        return r.min.x <= viewport.max.x && r.max.x >= viewport.min.x &&
               r.min.y <= viewport.max.y && r.max.y >= viewport.min.y;
    }
};

bool matches(const std::string& label, const std::string& query) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return !query.empty() && std::search(label.begin(), label.end(), query.begin(), query.end(),
        [&](char a, char b) { return lower(a) == lower(b); }) != label.end();
}

bool hasPort(const NodeGraphNode& node, NodeGraphId resource, const std::string& search) {
    for (const auto* ports : {&node.inputs, &node.outputs})
        for (const auto& port : *ports)
            if ((resource != noGraphId && port.resource == resource) || matches(port.label, search)) return true;
    return false;
}

void focus(NodeGraphCanvasState& state, const NodeGraphViewData& data, const NodeGraphLayout& layout,
           ImVec2 size, float dpi) {
    if (layout.nodes.empty()) return; // Preserve pending fit until the first node arrives.
    const auto request = std::exchange(state.focus, GraphFocus::None);
    if (request == GraphFocus::None) return;
    const auto frame = [&](NodeGraphRect r, float limit) {
        const float width = std::max(1.F, size.x / dpi - 24.F), height = std::max(1.F, size.y / dpi - 24.F);
        const float ratio = std::min(width / std::max(1.F, r.max.x - r.min.x),
                                     height / std::max(1.F, r.max.y - r.min.y));
        state.zoom = std::clamp(ratio, NodeGraphCanvas::minZoom, limit);
        state.panX = -center(r).x * state.zoom;
        state.panY = -center(r).y * state.zoom;
    };
    if (request == GraphFocus::FitAll)
        return frame({layout.origin, {layout.origin.x + layout.size.x, layout.origin.y + layout.size.y}}, 1.F);
    if (request == GraphFocus::Search && state.search.empty()) return;
    for (std::size_t i = 0; i < data.nodes.size(); ++i) {
        const auto& node = data.nodes[i];
        if (request == GraphFocus::Search ? matches(node.title, state.search) : node.id == state.selectedNode)
            return frame(layout.nodes[i], 1.25F);
    }
    for (std::size_t i = 0; i < data.nodes.size(); ++i) {
        const auto& node = data.nodes[i];
        if (request == GraphFocus::Search ? hasPort(node, noGraphId, state.search)
                                          : hasPort(node, state.selectedResource, {}))
            return frame(layout.nodes[i], 1.25F);
    }
    if (request == GraphFocus::Search) {
        for (std::size_t i = 0; i < data.groups.size(); ++i)
            if (matches(data.groups[i].label, state.search)) return frame(layout.groups[i], 1.F);
    } else {
        for (std::size_t i = 0; i < data.edges.size(); ++i) {
            if (data.edges[i].id != state.selectedEdge) continue;
            const auto box = layout.edges[i].bounds();
            return frame({{box.min.x - cardWidth, box.min.y - header},
                          {box.max.x + cardWidth, box.max.y + header}}, 1.F);
        }
    }
}

bool contains(NodeGraphRect r, ImVec2 p, float margin) {
    return p.x >= r.min.x - margin && p.y >= r.min.y - margin &&
           p.x <= r.max.x + margin && p.y <= r.max.y + margin;
}

float distanceSquared(ImVec2 p, ImVec2 a, ImVec2 b) {
    const float x = b.x - a.x, y = b.y - a.y;
    const float t = std::clamp(((p.x - a.x) * x + (p.y - a.y) * y) / std::max(.001F, x * x + y * y), 0.F, 1.F);
    const float dx = p.x - a.x - t * x, dy = p.y - a.y - t * y;
    return dx * dx + dy * dy;
}

struct Hit {
    std::size_t node = missing, edge = missing;
    const NodeGraphPort* port = nullptr;
    bool output = false;
    ImVec2 point{};
};

ImVec2 pinAt(const Camera& camera, NodeGraphRect box, bool output, std::size_t index) {
    return camera.point({output ? box.max.x : box.min.x, portY(box, index)});
}

bool visiblePin(ImVec2 p, std::size_t node, const Camera& camera, const NodeGraphLayout& layout) {
    if (!contains(camera.viewport, p, -1.F)) return false;
    // A pin may be covered even when its hit margin extends beyond the overlapping card.
    for (auto i = node + 1; i < layout.nodes.size(); ++i)
        if (contains(camera.rect(layout.nodes[i]), p, 0)) return false;
    return true;
}

Hit nearestPin(ImVec2 mouse, const Camera& camera, const NodeGraphViewData& data,
               const NodeGraphLayout& layout, float radius) {
    Hit hit;
    float best = radius * radius;
    for (std::size_t i = data.nodes.size(); i-- > 0;) {
        const auto& box = layout.nodes[i];
        const auto card = camera.rect(box);
        if (card.max.x - card.min.x < 8 * camera.dpi || !contains(card, mouse, radius)) continue;
        const auto& node = data.nodes[i];
        for (bool output : {false, true}) {
            const auto& pins = output ? node.outputs : node.inputs;
            for (std::size_t j = 0; j < pins.size(); ++j) {
                const auto p = pinAt(camera, box, output, j);
                const auto d = distanceSquared(mouse, p, p);
                if (d >= best || !visiblePin(p, i, camera, layout)) continue;
                best = d;
                hit = {i, missing, &pins[j], output, p};
            }
        }
        if (contains(card, mouse, 0)) break; // Pins behind the topmost card are not accessible.
    }
    return hit;
}

Hit pick(ImVec2 mouse, const Camera& camera, const NodeGraphViewData& data,
         const NodeGraphLayout& layout, bool editor) {
    auto hit = nearestPin(mouse, camera, data, layout, (editor ? 10.F : 6.F) * camera.dpi);
    if (hit.port) return hit;
    for (std::size_t i = layout.nodes.size(); i-- > 0;) {
        const auto r = camera.rect(layout.nodes[i]);
        if (!contains(r, mouse, 0)) continue;
        // Inspection-only diagrams also allow selecting the resource by its label.
        if (!editor && camera.scale >= .55F * camera.dpi) {
            const bool output = mouse.x > center(r).x;
            const auto& ports = output ? data.nodes[i].outputs : data.nodes[i].inputs;
            const float y = (mouse.y - r.min.y) / camera.scale - header - bodyPadding;
            if (y >= 0 && y < row * static_cast<float>(ports.size()))
                return {i, missing, &ports[static_cast<std::size_t>(y / row)], output};
        }
        return {i};
    }

    float nearest = 25.F * camera.dpi * camera.dpi;
    for (std::size_t i = 0; i < layout.edges.size(); ++i) {
        const auto curve = camera.project(layout.edges[i]);
        if (!contains(curve.bounds(), mouse, 5 * camera.dpi)) continue;
        auto a = curve.from;
        const int count = curve.pinReturn ? 48 : 24;
        for (int segment = 1; segment <= count; ++segment) {
            const auto b = curve.at(static_cast<float>(segment) / static_cast<float>(count));
            const float distance = distanceSquared(mouse, a, b);
            if (distance < nearest) {
                nearest = distance;
                hit.edge = i;
            }
            a = b;
        }
    }
    return hit;
}

using Mode = NodeGraphDrag::Mode;
constexpr auto graphPopup = "##graph-actions";

bool pastThreshold(const NodeGraphDrag& drag, const ImGuiIO& io, ImGuiMouseButton button) {
    return drag.moved || ImGui::IsMouseDragging(button) ||
           std::hypot(io.MousePos.x - drag.start.x, io.MousePos.y - drag.start.y) >= io.MouseDragThreshold;
}

float clampPan(float p) {
    const auto limit = NodeGraphCanvas::maxPan;
    return std::isfinite(p) ? std::clamp(p, -limit, limit) : 0.F;
}

void clearContext(NodeGraphCanvasState& state) {
    state.contextKind = GraphContext::None;
    state.contextNode = state.contextEdge = state.contextPort = noGraphId;
    state.contextGraphPos = {};
    state.contextRevision = 0;
}

void dismissContext(NodeGraphCanvasState& state) {
    if (ImGui::IsPopupOpen(graphPopup) && ImGui::BeginPopup(graphPopup)) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    clearContext(state);
}

const char* caption(const char* en, const char* tw, const char* zh) {
    return language() == Language::TraditionalChinese ? tw : language() == Language::Chinese ? zh : en;
}

ImVec4 portColor(GraphPortKind kind, ImVec4 fallback) {
    switch (kind) {
    case GraphPortKind::Flow: return {.90F,.92F,.98F,1};
    case GraphPortKind::Number: return {.42F,.76F,1.F,1};
    case GraphPortKind::Color: return {1.F,.72F,.36F,1};
    case GraphPortKind::UV: return {.76F,.60F,1.F,1};
    default: return fallback;
    }
}

NodeGraphRect ordered(ImVec2 a, ImVec2 b) {
    return {{std::min(a.x,b.x), std::min(a.y,b.y)}, {std::max(a.x,b.x), std::max(a.y,b.y)}};
}

struct Interaction {
    NodeGraphCanvasState& state;
    const NodeGraphViewData& data;
    const NodeGraphEditHooks& hooks;
    NodeGraphLayout& layout;
    const Camera& camera;
    const ImGuiIO& io = ImGui::GetIO();
    const bool canDisconnect = hooks.disconnect || hooks.disconnectMany;
    const bool canLink = hooks.connect || hooks.drawDropLinkContext;
    const bool editor = canLink || hooks.arrange || hooks.move || canDisconnect || hooks.drawNodeContext || hooks.removeNodes;
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_NoNavOverride) &&
                         contains(camera.viewport, io.MousePos, 0);
    bool panning = false;
    NodeGraphDrag& drag = state.drag;
    Hit source, target;
    std::vector<NodeGraphId> removed;
    NodeGraphPlacements placements;
    Hit detachedPort;
    std::vector<NodeGraphId> deletedNodes;

    void select(const Hit& hit) const {
        state.selection.clear();
        state.selectedNode = state.selectedEdge = state.selectedResource = noGraphId;
        if (hit.port && !editor) state.selectedResource = hit.port->resource;
        else if (hit.node != missing) state.selectedNode = data.nodes[hit.node].id;
        else if (hit.edge != missing) state.selectedEdge = data.edges[hit.edge].id;
    }

    void start(Mode mode, NodeGraphId id = noGraphId) const {
        drag = {};
        drag.mode = mode;
        drag.start = io.MousePos;
        drag.source = id;
        drag.revision = hooks.revision;
    }

    void detach(NodeGraphId id) {
        for (const auto& e : data.edges) if (e.id == id && e.removable) removed.push_back(e.id);
    }

    void press(const Hit& hit) {
        if (io.KeyAlt && canDisconnect) {
            if (hit.port) {
                if (hooks.disconnectPort) { detachedPort=hit; return; }
                const auto node = data.nodes[hit.node].id, pin = hit.port->resource;
                for (const auto& e : data.edges) {
                    const bool attached = hit.output ? e.from == node && e.resource == pin :
                        e.to == node && (e.input == noGraphId ? e.resource : e.input) == pin;
                    if (attached && e.removable) removed.push_back(e.id);
                }
            } else if (hit.edge != missing) detach(data.edges[hit.edge].id);
            return;
        }
        if (editor && hit.port) {
            if (canLink && hit.output && hit.port->editable) {
                start(Mode::Link, data.nodes[hit.node].id);
                drag.output = hit.port->resource;
            }
            return;
        }
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            select(hit);
            state.focus = hit.node == missing && hit.edge == missing ? GraphFocus::FitAll : GraphFocus::Selected;
            return;
        }
        if (hit.node != missing && (hooks.arrange || hooks.move)) {
            const auto id = data.nodes[hit.node].id;
            if (!state.selected(id)) select(hit);
            state.selectedNode = id;
            start(Mode::Move, id);
        } else {
            select(hit);
            if (!data.nodes.empty() && hit.node == missing && hit.edge == missing && hooks.arrange) start(Mode::Marquee);
        }
    }

    // Resolve per frame. A popup may outlive the entire view model from the release frame.
    Hit editableOutput(NodeGraphId id, NodeGraphId output) const {
        for (std::size_t i = 0; i < data.nodes.size(); ++i) {
            const auto& node = data.nodes[i];
            if (node.id != id) continue;
            for (std::size_t j = 0; j < node.outputs.size(); ++j) {
                const auto& port = node.outputs[j];
                if (port.resource != output || !port.editable) continue;
                const auto p = pinAt(camera, layout.nodes[i], true, j);
                if (visiblePin(p, i, camera, layout)) return {i, missing, &port, true, p};
                break;
            }
            break;
        }
        return {};
    }

    void link(const Hit& hit) {
        source = editableOutput(drag.source, drag.output);
        if (!source.port || !canLink) { drag = {}; return; }
        if (hovered && drag.moved) target = nearestPin(io.MousePos, camera, data, layout, 17.F * camera.dpi);
        if (!target.port || target.port == source.port) {
            target = {};
            // The source is never a snap target. Its normal hit box still cancels a drop back on the pin.
            if (hooks.drawDropLinkContext && hovered && drag.moved && hit.node == missing && hit.edge == missing &&
                ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::IsItemDeactivated()) {
                openMenu(GraphContext::DropLink, drag.source, noGraphId, drag.output);
                drag = {};
                return;
            }
            drag.target = drag.input = noGraphId;
            drag.checkedInput = false;
            drag.rejection.clear();
            return;
        }
        // A stationary pointer must not recompile a material or walk an
        // entire book every frame. Always validate again at the drop.
        if (drag.checkedInput && !target.output && drag.target == data.nodes[target.node].id &&
            drag.input == target.port->resource && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) return;
        drag.checkedInput = !target.output;
        drag.rejection.clear();
        drag.target = data.nodes[target.node].id;
        drag.input = target.port->resource;
        if (target.output) drag.rejection = caption("Connect to an input", "請連線至輸入端", "请连接输入端口");
        else if (!hooks.connect)
            drag.rejection = caption("Release on empty space to create a node", "在空白處放開以建立節點", "请在空白处松开以创建节点");
        else if (!target.port->editable) drag.rejection = caption("Read-only port", "此連接埠為唯讀", "此端口只读");
        else if (target.port->kind != source.port->kind)
            drag.rejection = caption("Incompatible port types", "連接埠類型不相容", "端口类型不匹配");
        else if (wires::closesCycle(data.edges, drag.source, drag.target))
            drag.rejection = caption("This connection would create a cycle", "此連線會形成循環", "此连接会形成环路");
        else if (hooks.validate)
            drag.rejection = hooks.validate(drag.source, drag.output, drag.target, drag.input);
    }

    void move() {
        const auto box = ordered(drag.start, io.MousePos);
        if (drag.mode == Mode::Marquee) {
            state.selection.clear();
            for (std::size_t i = 0; i < data.nodes.size(); ++i) {
                const auto r = camera.rect(layout.nodes[i]);
                if (r.min.x <= box.max.x && r.max.x >= box.min.x && r.min.y <= box.max.y && r.max.y >= box.min.y)
                    state.selection.push_back(data.nodes[i].id);
            }
            state.selectedNode = state.selection.empty() ? noGraphId : state.selection.front();
            return;
        }
        auto preview = data;
        for (std::size_t i = 0; i < data.nodes.size(); ++i) {
            const auto id = data.nodes[i].id;
            auto p = layout.nodes[i].min;
            if (state.selected(id)) {
                const auto limit = NodeGraphCanvas::maxPan;
                p.x = std::clamp(p.x + (io.MousePos.x - drag.start.x) / camera.scale, -limit, limit);
                p.y = std::clamp(p.y + (io.MousePos.y - drag.start.y) / camera.scale, -limit, limit);
                placements.emplace_back(id, p);
            }
            preview.nodes[i].position = p;
        }
        layout = NodeGraphCanvas::layout(preview);
    }

    void pan(const Hit& hit) {
        const bool context = drag.mode == Mode::Context;
        const auto button = context ? ImGuiMouseButton_Right : ImGuiMouseButton_Middle;
        if (pastThreshold(drag, io, button)) {
            // Count the movement before crossing the threshold and on the release frame.
            const auto dx = drag.moved ? io.MouseDelta.x : io.MousePos.x - drag.start.x;
            const auto dy = drag.moved ? io.MouseDelta.y : io.MousePos.y - drag.start.y;
            state.panX = clampPan(state.panX + dx / camera.dpi);
            state.panY = clampPan(state.panY + dy / camera.dpi);
            panning = drag.moved = true;
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }
        if (ImGui::IsMouseReleased(button)) {
            if (context && !drag.moved && hovered && ImGui::IsItemDeactivated()) contextClick(hit);
            drag = {};
        }
    }

    void update(const Hit& hit) {
        const bool down = ImGui::IsItemActive();
        const bool releasing = ImGui::IsItemDeactivated();
        const bool cancel = io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                            (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled);
        const bool popup = ImGui::IsPopupOpen(graphPopup);
        if (state.contextKind != GraphContext::None || popup) {
            // The dismissing click belongs to the popup, even if it is over a node.
            drag = {};
            if (cancel || !popup || state.contextKind == GraphContext::None ||
                hooks.revision != state.contextRevision) dismissContext(state);
            else if (state.contextKind == GraphContext::DropLink) {
                if (hooks.drawDropLinkContext) source = editableOutput(state.contextNode, state.contextPort);
                if (!source.port || !contains(camera.viewport, camera.point(state.contextGraphPos), 0))
                    dismissContext(state);
            }
            return;
        }
        if (cancel || (drag.mode != Mode::Idle && (drag.revision != hooks.revision ||
            (!down && !releasing) || !ImGui::IsMousePosValid())) ||
            (drag.mode == Mode::Link && ImGui::IsMouseClicked(ImGuiMouseButton_Right))) {
            drag = {};
            return;
        }
        if (drag.mode == Mode::Idle && hovered && ImGui::IsItemActivated()) {
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) press(hit);
            else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                start(Mode::Context);
                if (hit.node != missing) drag.source = data.nodes[hit.node].id;
                if (hit.edge != missing) drag.target = data.edges[hit.edge].id;
            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) start(Mode::Pan);
        }
        if (drag.mode == Mode::Context || drag.mode == Mode::Pan) pan(hit);
        else if (drag.mode != Mode::Idle) {
            drag.moved = pastThreshold(drag, io, ImGuiMouseButton_Left);
            if (drag.mode == Mode::Link) link(hit);
            else if (drag.moved) move();
        }
        const bool keyboard = ImGui::IsWindowFocused() && !io.WantTextInput && !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        if (keyboard && !io.KeyAlt && !io.KeyCtrl && !io.KeyShift && !io.KeySuper) {
            if ((hovered || (editor && ImGui::IsItemFocused() &&
                             (state.selectedNode != noGraphId || state.selectedEdge != noGraphId))) &&
                ImGui::IsKeyPressed(ImGuiKey_F, false)) state.focus = GraphFocus::FitAll;
            if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                if (hooks.removeNodes && state.selectedNode != noGraphId) {
                    for (const auto& node : data.nodes)
                        if (state.selected(node.id)) deletedNodes.push_back(node.id);
                } else if (canDisconnect && state.selectedEdge != noGraphId) detach(state.selectedEdge);
            }
        }
    }

    void openMenu(GraphContext kind, NodeGraphId node, NodeGraphId edge, NodeGraphId port = noGraphId) const {
        state.contextKind = kind;
        state.contextNode = node;
        state.contextEdge = edge;
        state.contextPort = port;
        state.contextRevision = hooks.revision;
        state.contextGraphPos = camera.unproject(io.MousePos);
        ImGui::OpenPopup(graphPopup);
    }

    void contextClick(const Hit& hit) {
        const auto node = hit.node == missing ? noGraphId : data.nodes[hit.node].id;
        const auto edge = hit.edge == missing ? noGraphId : data.edges[hit.edge].id;
        if (node != drag.source || edge != drag.target) return;
        if (node != noGraphId) {
            if (!state.selected(node)) select(Hit{hit.node});
            if (!hooks.drawNodeContext) return;
            openMenu(GraphContext::Node, node, edge);
        } else if (edge != noGraphId) {
            if (!canDisconnect) return;
            select(hit);
            openMenu(GraphContext::Edge, node, edge);
        } else openMenu(GraphContext::Background, node, edge);
    }

    void menu() {
        if (ImGui::BeginPopup(graphPopup)) {
            const auto observe = [&](GraphPart part, NodeGraphId targetId, NodeGraphId port = noGraphId) {
                if (hooks.observe) hooks.observe(part, targetId, port, camera.point(state.contextGraphPos));
            };
            if (state.contextKind == GraphContext::DropLink) {
                // Hint the native placer during measurement. It still handles monitor edges and fallbacks.
                if (ImGui::IsWindowAppearing() && source.point.x > camera.point(state.contextGraphPos).x)
                    ImGui::GetCurrentWindow()->AutoPosLastDirection = ImGuiDir_Left;
                observe(GraphPart::DropLinkContext, state.contextNode, state.contextPort);
                hooks.drawDropLinkContext(state.contextNode, state.contextPort, state.contextGraphPos);
            } else if (state.contextKind == GraphContext::Background) {
                observe(GraphPart::BackgroundContext, noGraphId);
                if (hooks.drawBackgroundContext) hooks.drawBackgroundContext(state.contextGraphPos);
                if (ImGui::MenuItem(caption("Frame All", "顯示全部", "显示全部"), "F", false, !layout.nodes.empty()))
                    state.focus = GraphFocus::FitAll;
            } else if (state.contextKind == GraphContext::Node) {
                if (hooks.drawNodeContext && std::any_of(data.nodes.begin(), data.nodes.end(),
                    [&](const auto& node) { return node.id == state.contextNode; })) {
                    observe(GraphPart::NodeContext, state.contextNode);
                    hooks.drawNodeContext(state.contextNode);
                } else ImGui::CloseCurrentPopup();
            } else {
                const auto it = std::find_if(data.edges.begin(), data.edges.end(),
                    [&](const auto& edge) { return edge.id == state.contextEdge; });
                if (it == data.edges.end() || !canDisconnect) ImGui::CloseCurrentPopup();
                else {
                    observe(GraphPart::EdgeContext, it->id);
                    if (ImGui::MenuItem(caption("Disconnect", "中斷連線", "断开连线"), "Del", false, it->removable))
                        detach(it->id);
                    if (hooks.observe) hooks.observe(GraphPart::Disconnect, it->id, noGraphId,
                        center({ImGui::GetItemRectMin(), ImGui::GetItemRectMax()}));
                }
            }
            ImGui::EndPopup();
        }
        if (!ImGui::IsPopupOpen(graphPopup)) clearContext(state);
    }

    void submit() {
        if (!deletedNodes.empty()) {
            hooks.removeNodes(deletedNodes);
            return;
        }
        if (detachedPort.port) {
            hooks.disconnectPort(data.nodes[detachedPort.node].id,detachedPort.port->resource,detachedPort.output);
            return;
        }
        if (!removed.empty()) {
            if (removed.size() == 1 && hooks.disconnect) hooks.disconnect(removed.front());
            else if (hooks.disconnectMany) hooks.disconnectMany(removed);
            return;
        }
        if (drag.mode == Mode::Idle || drag.mode == Mode::Context || drag.mode == Mode::Pan ||
            !ImGui::IsMouseReleased(ImGuiMouseButton_Left))
            return;
        const auto done = std::exchange(drag, {});
        if (!ImGui::IsItemDeactivated()) return;
        // Keep the group intact on mouse down so any member can move it.
        // A click without movement returns to ordinary single selection.
        if (!done.moved) {
            if (done.mode == Mode::Move) state.selection.clear();
            return;
        }
        if (done.mode == Mode::Link && hooks.connect && hovered && target.port && done.rejection.empty())
            hooks.connect(done.source, done.output, done.target, done.input);
        if (done.mode == Mode::Move && !placements.empty()) {
            if (hooks.arrange) hooks.arrange(placements);
            else if (hooks.move) hooks.move(done.source, {(io.MousePos.x - done.start.x) / camera.scale,
                                                          (io.MousePos.y - done.start.y) / camera.scale});
        }
    }
};

ImU32 ink(ImVec4 color, float opacity = 1) {
    color.w *= opacity;
    return ImGui::GetColorU32(color);
}

struct WireStyle { GraphTone tone; const char* label; };

WireStyle wireStyle(GraphEdgeStyle style) {
    switch (style) {
    case GraphEdgeStyle::RAW: return {GraphTone::Accent, "Read after write (RAW)"};
    case GraphEdgeStyle::WAR: return {GraphTone::Amber, "Write after read (WAR)"};
    case GraphEdgeStyle::WAW: return {GraphTone::Rose, "Write after write (WAW)"};
    case GraphEdgeStyle::Subpass: return {GraphTone::Violet, "Subpass dependency"};
    case GraphEdgeStyle::LocalRead: return {GraphTone::Amber, "Local read by region"};
    default: return {GraphTone::Neutral, "Explicit dependency"};
    }
}

struct Painter {
    ImDrawList& draw;
    const Camera& camera;
    const NodeGraphCanvasState& state;
    const Hit& hit;
    const Interaction& interaction;
    const ThemeTokens theme = ThemeTokens::dark();
    const float k = camera.scale;
    const float dpi = camera.dpi;

    void mark(GraphPart part, NodeGraphId id, NodeGraphId pin, ImVec2 p) const {
        if (interaction.hooks.observe && contains({draw.GetClipRectMin(), draw.GetClipRectMax()}, p, -1.F))
            interaction.hooks.observe(part, id, pin, p);
    }

    void gesture() const {
        const auto& drag = state.drag;
        if (drag.mode == Mode::Marquee && drag.moved) {
            const auto box = ordered(drag.start, interaction.io.MousePos);
            draw.AddRectFilled(box.min, box.max, ink(theme.accent,.12F));
            draw.AddRect(box.min, box.max, ink(theme.accent), 0, dpi);
            mark(GraphPart::Marquee, noGraphId, noGraphId, center(box));
        }
        const bool pending = state.contextKind == GraphContext::DropLink;
        if (!interaction.source.port || (!pending && (drag.mode != Mode::Link || !drag.moved))) return;
        const auto& src = interaction.source;
        const auto& dst = interaction.target;
        const bool rejected = !drag.rejection.empty();
        const auto color = ink(rejected ? theme.error : dst.port ? theme.accent :
                               portColor(src.port->kind, theme.accent));
        const auto mouse = pending ? camera.point(state.contextGraphPos) : interaction.io.MousePos;
        const auto end = dst.port ? dst.point : ImVec2{
            std::clamp(mouse.x, camera.viewport.min.x, camera.viewport.max.x),
            std::clamp(mouse.y, camera.viewport.min.y, camera.viewport.max.y)};
        const auto from = camera.rect(interaction.layout.nodes[src.node]);
        const auto to = dst.port ? camera.rect(interaction.layout.nodes[dst.node]) : NodeGraphRect{end,end};
        const auto curve = wires::preview(src.point, end, k, camera.viewport, from, to, dst.output);
        wires::dashed(draw, curve, color, dpi);
        draw.AddCircle(src.point, 8.F * dpi, color, 0, 1.6F * dpi);
        mark(GraphPart::Preview, pending ? state.contextNode : drag.source,
             pending ? state.contextPort : drag.output, curve.at(.5F));
        if (dst.port) {
            draw.AddCircleFilled(end, 13.F * dpi, ink(rejected ? theme.error : theme.accent,.22F));
            draw.AddCircle(end, 9.F * dpi, color, 0, 2.F * dpi);
            mark(rejected ? GraphPart::Rejected : GraphPart::Snap, drag.target, drag.input, end);
        }
    }

    // Measure and clip on UTF-8 glyph boundaries. Rounding bounds the atlas sizes used while zooming.
    void label(const std::string& text, ImVec2 at, float width, float font, ImU32 color, bool right = false) const {
        if (text.empty() || width < font) return;
        auto* face = ImGui::GetFont();
        const char* first = text.c_str();
        const char* end = first + std::min(text.size(), text.find_first_of("\r\n"));
        if (first == end) return;
        const char* remaining = nullptr;
        float used = face->CalcTextSizeA(font, width, 0, first, end, &remaining).x;
        const bool clipped = remaining < end;
        if (clipped) {
            const float dots = face->CalcTextSizeA(font, width, 0, "...").x;
            if (width <= dots) return;
            // Keep the distinguishing suffix when several names share a prefix.
            const auto split = text.find_last_of("-_/.: ", static_cast<std::size_t>(end - first) - 1);
            const char* tail = split == std::string::npos ? end : first + split + 1;
            const char* stop = nullptr;
            float suffix = face->CalcTextSizeA(font, width - dots, 0, tail, end, &stop).x;
            if (stop != end || suffix >= width - dots) suffix = 0;
            used = face->CalcTextSizeA(font, width - dots - suffix, 0, first, end, &remaining).x;
            draw.AddText(face, font, {at.x + used, at.y}, color, "...");
            if (suffix > 0) draw.AddText(face, font, {at.x + used + dots, at.y}, color, tail, end);
        }
        if (right && !clipped) at.x += width - used;
        draw.AddText(face, font, at, color, first, remaining);
    }

    void background() const {
        const NodeGraphRect r{draw.GetClipRectMin(), draw.GetClipRectMax()};
        draw.AddRectFilled(r.min, r.max, ink(theme.recessed));
        float step = 22 * k;
        while (step < 15 * dpi) step *= 2;
        const auto offset = [step](float value) { return value - std::floor(value / step) * step; };
        const float x0 = r.min.x + offset(camera.origin.x - r.min.x);
        const float y0 = r.min.y + offset(camera.origin.y - r.min.y);
        const float dot = std::max(1.F, std::round(1.35F * dpi));
        const auto color = ink(theme.border, .75F);
        for (float x = x0; x < r.max.x; x += step)
            for (float y = y0; y < r.max.y; y += step)
                draw.AddRectFilled({x, y}, {x + dot, y + dot}, color);
    }

    void group(const NodeGraphGroup& group, NodeGraphRect box) const {
        auto r = camera.rect(box);
        const float font = std::round(std::max(9.F * dpi, 13.F * k));
        const float height = std::max(groupHeader * k, font + 4 * dpi);
        r.min.y -= height - groupHeader * k;
        if (!camera.visible(r)) return;
        const auto tone = graphColor(group.tone);
        const bool matched = matches(group.label, state.search);
        draw.AddRectFilled(r.min, r.max, ink(tone, .085F), 11 * k);
        draw.AddRect(r.min, r.max, ink(matched ? theme.warning : tone, matched ? 1.F : .68F), 11 * k, 1.4F * dpi);
        const float padding = std::min(inset * k, 10.F * dpi);
        label(group.label, {r.min.x + padding, r.min.y + .5F * (height - font)},
              r.max.x - r.min.x - padding * 2, font, ink(tone));
    }

    void edge(const NodeGraphEdge& edge, const NodeGraphWire& wire, std::size_t index) const {
        const auto curve = camera.project(wire);
        const auto box = curve.bounds();
        if (!camera.visible(box)) return;
        const bool selected = state.selectedEdge == edge.id;
        const bool active = hit.edge == index || selected || state.selected(edge.from) ||
            state.selected(edge.to) || (edge.resource != noGraphId && state.selectedResource == edge.resource);
        if (!active && box.max.x - box.min.x < dpi && box.max.y - box.min.y < dpi) return;
        const bool local = edge.style == GraphEdgeStyle::LocalRead, subpass = edge.style == GraphEdgeStyle::Subpass;
        auto tone = graphColor(wireStyle(edge.style).tone);
        if (interaction.editor) {
            for (const auto& node : interaction.data.nodes) if (node.id == edge.from) {
                for (const auto& pin : node.outputs) if (pin.resource == edge.resource)
                    tone = portColor(pin.kind, tone);
                break;
            }
        }
        if (selected) tone = theme.accent;
        const auto color = ink(tone, active || local || subpass ? 1.F : .72F);
        const float width = (active ? 2.9F : local || subpass ? 2.1F : 1.5F) * dpi;
        const auto stroke = [&](ImU32 paint, float thickness) {
            const auto cubic = [&](const NodeGraphWire& arc) {
                draw.AddBezierCubic(arc.from, arc.fromControl, arc.toControl, arc.to, paint, thickness);
            };
            if (curve.pinReturn) {
                const auto [rise, fall] = wires::turns(curve);
                cubic(rise);
                draw.AddLine(rise.to, fall.from, paint, thickness);
                cubic(fall);
            } else cubic(curve);
        };
        if (selected) stroke(ink(tone,.30F), width + 7 * dpi);
        if (active || local || subpass) stroke(ink(tone, .21F), width + 3 * dpi);
        stroke(color, width);
        const auto p = curve.at(.5F), before = curve.at(.45F);
        mark(GraphPart::Wire, edge.id, noGraphId, p);
        const float dx = p.x - before.x, dy = p.y - before.y;
        const float length = std::hypot(dx, dy);
        if (length < .45F * dpi) return;
        const float factor = std::min(5.5F * dpi, 4.F * length) / length;
        const float x = dx * factor, y = dy * factor;
        draw.AddTriangleFilled({p.x + x, p.y + y}, {p.x - x + y, p.y - y - x}, {p.x - x - y, p.y - y + x}, color);
        if (local || subpass) {
            const auto mark = curve.at(.22F);
            if (local) draw.AddCircleFilled(mark, 3.F * dpi, color);
            else draw.AddLine({mark.x + y, mark.y - x}, {mark.x - y, mark.y + x}, color, 2 * dpi);
        }
    }

    void ports(NodeGraphId id, const std::vector<NodeGraphPort>& ports, NodeGraphRect box, bool output, ImVec4 tone) const {
        const auto r = camera.rect(box);
        const float font = std::round(std::max(9.F * dpi, 12.F * k));
        const float radius = std::min(std::max(3.5F * dpi, 5.5F * k), std::min(7.F * dpi, 8.F * k));
        for (std::size_t j = 0; j < ports.size(); ++j) {
            const auto& port = ports[j];
            const auto p = pinAt(camera, box, output, j);
            if (p.y + row * k < camera.viewport.min.y || p.y - row * k > camera.viewport.max.y) continue;
            const bool selected = hit.port == &port ||
                (port.resource != noGraphId && port.resource == state.selectedResource);
            const bool matched = matches(port.label, state.search);
            const auto color = ink(matched ? theme.warning : selected ? theme.text : portColor(port.kind,tone),
                                   port.editable ? 1.F : .5F);
            mark(output ? GraphPart::Output : GraphPart::Input, id, port.resource, p);
            if (port.kind == GraphPortKind::Flow) {
                const auto triangle = [&](float s, ImU32 fill) {
                    draw.AddTriangleFilled({p.x-s, p.y-s}, {p.x+s*1.25F, p.y}, {p.x-s, p.y+s}, fill);
                };
                triangle(radius, color);
                if (!output) triangle(radius * .48F, ink(theme.surface));
            } else {
                draw.AddCircleFilled(p, radius, color);
                if (!output && radius >= 1.7F) draw.AddCircleFilled(p, radius * .55F, ink(theme.surface));
            }
            if (selected) draw.AddCircle(p, radius + 2.F * dpi, color, 0, 1.F * dpi);
            if (k < .55F * dpi) continue;
            const float x = output ? center(r).x + 3 * k : r.min.x + 10 * k;
            label(port.label, {x, p.y - font * .5F}, (cardWidth * .5F - 13) * k, font,
                  selected || matched ? color : ink(theme.muted), output);
        }
    }

    void node(const NodeGraphNode& node, NodeGraphRect box, std::size_t i) const {
        const auto r = camera.rect(box);
        if (!camera.visible(r)) return;
        const auto tone = node.tint.w > 0 ? node.tint : graphColor(node.tone);
        const bool selected = state.selected(node.id), hovered = hit.node == i;
        mark(GraphPart::Node, node.id, noGraphId, {center(r).x, r.min.y + header * .5F * k});
        const bool matched = matches(node.title, state.search) || hasPort(node, noGraphId, state.search);
        const bool related = state.selectedResource != noGraphId && hasPort(node, state.selectedResource, {});
        const auto outline = matched ? theme.warning : selected ? theme.accent : hovered || related ? tone : theme.border;
        if (r.max.x - r.min.x < 8 * dpi) {
            // An overview may put thousands of subpixel cards into a single draw list.
            const ImVec2 end{std::max(r.max.x, r.min.x + dpi), std::max(r.max.y, r.min.y + dpi)};
            draw.AddRectFilled(r.min, end, ink(matched || selected ? outline : tone));
            return;
        }
        const float radius = 8 * k;
        draw.AddRectFilled(r.min, r.max, ink(theme.surface), radius);
        const float bottom = r.min.y + header * k;
        draw.AddRectFilled(r.min, {r.max.x, bottom}, ink(tone, selected ? .29F : hovered ? .22F : .14F),
                           radius, ImDrawFlags_RoundCornersTop);
        draw.AddRect(r.min, r.max, ink(outline), radius, (matched || selected ? 2.F : 1.F) * dpi);
        draw.AddRectFilled({r.min.x + 4 * k, r.min.y + 6 * k}, {r.min.x + 8 * k, bottom - 6 * k}, ink(tone), 2 * k);
        const float title = std::round(std::max(9.F * dpi, 14.F * k));
        const float small = std::round(std::max(9.F * dpi, 12.F * k));
        const float x = r.min.x + 14 * k, width = (cardWidth - 24) * k;
        const bool twoLines = header * k >= title + small + 4.F * dpi;
        const float textY = r.min.y + (twoLines ? 4 * k : std::max(0.F, (header * k - title) * .5F));
        if (textY + title <= r.max.y)
            label(node.title, {x, textY}, width, title, ink(matched ? theme.warning : theme.text));
        const float secondY = twoLines ? bottom - small - 4 * k : std::max(textY + title, bottom) + 3 * k;
        if (secondY + small <= r.max.y) {
            const float badge = std::min(width * .5F, 91 * k);
            label(node.type, {x, secondY}, node.badge.empty() ? width : width - badge - 3 * k, small, ink(tone));
            if (!node.badge.empty()) {
                const float left = x + width - badge;
                draw.AddRectFilled({left, secondY - k}, {x + width, secondY + small + k}, ink(tone, .13F), 4 * k);
                label(node.badge, {left + 4 * k, secondY}, badge - 8 * k, small, ink(theme.text), true);
            }
        }
        ports(node.id, node.inputs, box, false, tone);
        ports(node.id, node.outputs, box, true, tone);
    }
};

} // namespace

NodeGraphCanvasState NodeGraphCanvas::draw(const char* id, const NodeGraphViewData& data,
                                           const NodeGraphCanvasState& state, ImVec2 size,
                                           const NodeGraphEditHooks& hooks) {
    const auto available = ImGui::GetContentRegionAvail();
    if (!(size.x > 0) || !std::isfinite(size.x)) size.x = std::max(1.F, available.x);
    if (!(size.y > 0) || !std::isfinite(size.y)) size.y = std::max(1.F, available.y);
    ImGui::InvisibleButton(id, size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                                     ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_EnableNav);
    ScopedId popupScope(id);
    auto next = state;
    const auto inactive = [&] {
        next.drag = {};
        dismissContext(next);
        return next;
    };
    if (!ImGui::IsItemVisible()) return inactive();
    const NodeGraphRect viewport{ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
    const auto metrics = UiMetrics::fromScale(std::clamp(ImGui::GetStyle().FontScaleDpi, .75F, 3.F));
    const float dpi = metrics.scale;
    auto& draw = *ImGui::GetWindowDrawList();
    const auto message = [&](const char* text) {
        draw.PushClipRect(viewport.min, viewport.max, true);
        draw.AddRectFilled(viewport.min, viewport.max, ink(ThemeTokens::dark().recessed));
        draw.AddText({viewport.min.x + metrics.padding, viewport.min.y + metrics.padding},
                     ink(ThemeTokens::dark().muted), text);
        draw.PopClipRect();
    };
    NodeGraphLayout graph;
    try {
        graph = layout(data);
    } catch (const std::invalid_argument& error) {
        message(error.what());
        return inactive();
    }
    if (size.x <= 3 * metrics.padding || size.y <= 3 * metrics.padding) {
        message(caption("Expand the canvas", "請放大畫布", "请放大画布"));
        return inactive();
    }

    if (graph.nodes.empty() && next.drag.mode != Mode::Context && next.drag.mode != Mode::Pan) next.drag = {};
    if (!next.selection.empty() &&
        std::find(next.selection.begin(), next.selection.end(), next.selectedNode) == next.selection.end())
        next.selection.clear();
    next.zoom = std::isfinite(next.zoom) ? std::clamp(next.zoom, minZoom, maxZoom) : 1.F;
    focus(next, data, graph, size, dpi);
    next.panX = clampPan(next.panX);
    next.panY = clampPan(next.panY);
    const auto& io = ImGui::GetIO();
    Camera camera(viewport, dpi, next);
    if (camera.viewport.max.x - camera.viewport.min.x < 4 || camera.viewport.max.y - camera.viewport.min.y < 4)
        return inactive();
    Interaction interaction{next, data, hooks, graph, camera};
    if (interaction.hovered && ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY) &&
        next.drag.mode == Mode::Idle && next.contextKind == GraphContext::None &&
        std::isfinite(io.MouseWheel) && io.MouseWheel != 0) {
        const auto pivot = center(viewport);
        const float zoom = std::clamp(next.zoom * std::pow(1.18F, io.MouseWheel), minZoom, maxZoom);
        const float ratio = zoom / next.zoom;
        next.panX = clampPan(next.panX + ((io.MousePos.x - pivot.x) / dpi - next.panX) * (1.F - ratio));
        next.panY = clampPan(next.panY + ((io.MousePos.y - pivot.y) / dpi - next.panY) * (1.F - ratio));
        next.zoom = zoom;
        camera = Camera(viewport, dpi, next);
    }
    const bool pan = next.drag.mode == Mode::Pan || (next.drag.mode == Mode::Context && next.drag.moved);
    Hit hit = interaction.hovered && !pan ? pick(io.MousePos, camera, data, graph, interaction.editor) : Hit{};
    interaction.update(hit);
    if (interaction.panning || next.focus != GraphFocus::None) {
        focus(next, data, graph, size, dpi);
        camera = Camera(viewport, dpi, next);
        hit = {};
    }

    draw.PushClipRect(viewport.min, viewport.max, true);
    const Painter painter{draw, camera, next, hit, interaction};
    painter.background();
    if (graph.nodes.empty()) {
        const auto* hint = hooks.emptyHint.empty() ? caption("No nodes", "尚無節點", "暂无节点") : hooks.emptyHint.c_str();
        const float wrap = size.x - 2 * metrics.padding;
        const auto extent = ImGui::CalcTextSize(hint, nullptr, false, wrap);
        const auto mid = center(viewport);
        draw.AddText(nullptr, 0, {mid.x - extent.x * .5F, mid.y - extent.y * .5F},
                     ink(painter.theme.muted), hint, nullptr, wrap);
    }
    for (std::size_t i = 0; i < data.groups.size(); ++i) painter.group(data.groups[i], graph.groups[i]);
    for (std::size_t i = 0; i < data.edges.size(); ++i) painter.edge(data.edges[i], graph.edges[i], i);
    for (std::size_t i = 0; i < data.nodes.size(); ++i) painter.node(data.nodes[i], graph.nodes[i], i);
    painter.gesture();
    draw.AddRect(viewport.min, viewport.max, ink(painter.theme.border));
    draw.PopClipRect();

    const bool readOnly = hit.port && interaction.editor && !hit.port->editable;
    if (readOnly) ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
    else if (hit.node != missing || hit.edge != missing) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (!next.drag.rejection.empty()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
        ImGui::SetTooltip("%s", next.drag.rejection.c_str());
    } else if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && !ImGui::IsItemActive()) {
        if (hit.node != missing) {
            const auto& node = data.nodes[hit.node];
            if (hit.port) {
                const auto* hint = readOnly ? caption("Read-only port", "此連接埠為唯讀", "此端口只读") :
                                              tr(hit.output ? "输出端口" : "输入端口");
                ImGui::SetTooltip("%s\n%s    %s", node.title.c_str(), hint, hit.port->label.c_str());
            } else ImGui::SetTooltip("%s\n%s    %s", node.title.c_str(), node.type.c_str(), node.badge.c_str());
        } else if (hit.edge != missing) {
            const auto& edge = data.edges[hit.edge];
            const auto title = [&](NodeGraphId node) {
                return std::find_if(data.nodes.begin(), data.nodes.end(),
                    [=](const auto& n) { return n.id == node; })->title.c_str();
            };
            const auto* hint = !interaction.editor ? tr(wireStyle(edge.style).label) : edge.removable ?
                caption("Right-click or Delete to disconnect", "按右鍵或 Delete 中斷連線", "右键或 Delete 断开") :
                caption("Fixed connection", "固定連線", "固定连接");
            ImGui::SetTooltip("%s\n%s -> %s", hint, title(edge.from), title(edge.to));
        }
    }
    if (next.contextKind != GraphContext::None) interaction.menu();
    interaction.submit();
    return next;
}

} // namespace azurerender::ui
