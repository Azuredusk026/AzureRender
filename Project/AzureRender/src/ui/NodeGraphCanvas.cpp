#include "NodeGraphCanvas.hpp"

#include "ThemeTokens.hpp"
#include "UiMetrics.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace azurerender::ui {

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
           selectedResource == other.selectedResource && search == other.search && focus == other.focus;
}

ImVec2 NodeGraphWire::at(float t) const {
    const float s = 1.F - t, p = s * s * s, q = 3 * s * s * t, r = 3 * s * t * t, u = t * t * t;
    return {from.x * p + fromControl.x * q + toControl.x * r + to.x * u,
            from.y * p + fromControl.y * q + toControl.y * r + to.y * u};
}

NodeGraphRect NodeGraphWire::bounds() const {
    const auto x = std::minmax({from.x, fromControl.x, toControl.x, to.x});
    const auto y = std::minmax({from.y, fromControl.y, toControl.y, to.y});
    return {{x.first, y.first}, {x.second, y.second}};
}

namespace {

constexpr float cardWidth = 238, header = 46, row = 21, bodyPadding = 6;
constexpr float blockGap = 74, laneGap = 28, memberGap = 44, inset = 14, groupHeader = 34, feedbackLift = 76;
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

void routeWires(NodeGraphLayout& graph, const std::vector<NodeGraphEdge>& edges) {
    // Read and write ports can share rows at both ends. Assign their lanes by
    // stable edge ID without reordering the caller's array.
    const auto anchors = [&](std::size_t i) {
        const auto& wire = graph.edges[i];
        return std::tie(wire.from.x, wire.from.y, wire.to.x, wire.to.y, edges[i].feedback);
    };
    std::vector<std::size_t> order(edges.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](auto left, auto right) {
        const auto a = anchors(left), b = anchors(right);
        return a == b ? edges[left].id < edges[right].id : a < b;
    });
    float top = 0, bottom = graph.size.y;
    for (std::size_t first = 0; first < order.size();) {
        auto end = first + 1;
        while (end < order.size() && anchors(order[first]) == anchors(order[end])) ++end;
        constexpr float spacing = 20; // 15 logical pixels between cubic midpoints.
        const float middle = .5F * static_cast<float>(end - first - 1);
        for (auto i = first; i < end; ++i) {
            auto& wire = graph.edges[order[i]];
            const float lane = static_cast<float>(i - first);
            wire.fromControl = wire.from;
            wire.toControl = wire.to;
            if (edges[order[i]].feedback) {
                wire.fromControl.y = wire.toControl.y = std::min(wire.from.y, wire.to.y) - feedbackLift - lane * spacing;
            } else {
                const float tangent = std::max(18.F, (wire.to.x - wire.from.x) * .45F);
                wire.fromControl.x += tangent;
                wire.toControl.x -= tangent;
                wire.fromControl.y += (lane - middle) * spacing;
                wire.toControl.y += (lane - middle) * spacing;
            }
            const auto box = wire.bounds();
            top = std::min(top, box.min.y);
            bottom = std::max(bottom, box.max.y);
        }
        first = end;
    }
    graph.size.y = bottom - top;
    if (top >= 0) return;
    for (auto* boxes : {&graph.nodes, &graph.groups})
        for (auto& box : *boxes) {
            box.min.y -= top;
            box.max.y -= top;
        }
    for (auto& wire : graph.edges) {
        wire.from.y -= top;
        wire.to.y -= top;
        wire.fromControl.y -= top;
        wire.toControl.y -= top;
    }
}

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
            returnSpace = feedbackLift;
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
    result.edges.reserve(data.edges.size());
    for (const auto& edge : data.edges) {
        const auto a = index(edge.from), b = index(edge.to);
        const auto src = result.nodes[a], dst = result.nodes[b];
        if (edge.feedback) {
            result.edges.push_back({{src.max.x - inset, src.min.y}, {dst.min.x + inset, dst.min.y}});
        } else {
            const auto& from = data.nodes[a];
            const auto& to = data.nodes[b];
            result.edges.push_back({{src.max.x, anchor(src, from.outputs, from.inputs, edge.resource)},
                                    {dst.min.x, anchor(dst, to.inputs, to.outputs,
                                                       edge.input == noGraphId ? edge.resource : edge.input)}});
        }
    }
    routeWires(result, data.edges);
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
    }

    ImVec2 point(ImVec2 p) const { return {origin.x + p.x * scale, origin.y + p.y * scale}; }
    NodeGraphRect rect(NodeGraphRect r) const { return {point(r.min), point(r.max)}; }
    NodeGraphWire project(const NodeGraphWire& wire) const {
        return {point(wire.from), point(wire.to), point(wire.fromControl), point(wire.toControl)};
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
    if (request == GraphFocus::FitAll) return frame({{}, layout.size}, 1.F);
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
};

Hit pick(ImVec2 mouse, const Camera& camera, const NodeGraphViewData& data, const NodeGraphLayout& layout) {
    Hit hit;
    const float radius = std::min(6.F * camera.dpi, 10.F * camera.scale);
    for (std::size_t i = 0; i < layout.nodes.size(); ++i) {
        const auto r = camera.rect(layout.nodes[i]);
        if (!contains(r, mouse, radius)) continue;
        const bool output = mouse.x > center(r).x;
        const auto& ports = output ? data.nodes[i].outputs : data.nodes[i].inputs;
        const float y = (mouse.y - r.min.y) / camera.scale - header - bodyPadding;
        if (y >= 0 && y < row * static_cast<float>(ports.size()) &&
            (camera.scale >= .55F * camera.dpi || std::abs(mouse.x - (output ? r.max.x : r.min.x)) <= radius))
            return {i, missing, &ports[static_cast<std::size_t>(y / row)], output};
        if (contains(r, mouse, 0)) return {i};
    }
    float nearest = 25.F * camera.dpi * camera.dpi;
    for (std::size_t i = 0; i < layout.edges.size(); ++i) {
        const auto curve = camera.project(layout.edges[i]);
        if (!contains(curve.bounds(), mouse, 5 * camera.dpi)) continue;
        auto a = curve.from;
        for (int segment = 1; segment <= 24; ++segment) {
            const auto b = curve.at(static_cast<float>(segment) / 24.F);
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

void select(NodeGraphCanvasState& state, const NodeGraphViewData& data, const Hit& hit) {
    state.selectedNode = state.selectedEdge = state.selectedResource = noGraphId;
    if (hit.port && hit.port->resource != noGraphId) state.selectedResource = hit.port->resource;
    else if (hit.node != missing) state.selectedNode = data.nodes[hit.node].id;
    else if (hit.edge != missing) state.selectedEdge = data.edges[hit.edge].id;
}

void proposeEdit(const NodeGraphEditHooks& hooks, const NodeGraphViewData& data,
                 const NodeGraphLayout& layout, const Camera& camera, const Hit& hit) {
    if (hooks.disconnect && hit.edge != missing && ImGui::GetIO().KeyAlt && ImGui::IsItemClicked())
        hooks.disconnect(data.edges[hit.edge].id);
    if ((!hooks.move && !hooks.connect) || !ImGui::IsItemDeactivated() ||
        !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) return;
    const auto delta = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
    if (delta.x == 0 && delta.y == 0) return;
    const auto source = pick(ImGui::GetIO().MouseClickedPos[0], camera, data, layout);
    if (source.node == missing) return;
    const auto id = data.nodes[source.node].id;
    if (!source.port && hooks.move)
        hooks.move(id, {delta.x / camera.scale, delta.y / camera.scale});
    if (source.port && source.output && hit.port && !hit.output && hooks.connect)
        hooks.connect(id, source.port->resource, data.nodes[hit.node].id, hit.port->resource);
}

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
    const ThemeTokens theme = ThemeTokens::dark();
    const float k = camera.scale;
    const float dpi = camera.dpi;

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
        const bool active = hit.edge == index || state.selectedEdge == edge.id || edge.from == state.selectedNode ||
            edge.to == state.selectedNode || (edge.resource != noGraphId && state.selectedResource == edge.resource);
        if (!active && box.max.x - box.min.x < dpi && box.max.y - box.min.y < dpi) return;
        const bool local = edge.style == GraphEdgeStyle::LocalRead, subpass = edge.style == GraphEdgeStyle::Subpass;
        const auto tone = graphColor(wireStyle(edge.style).tone);
        const auto color = ink(tone, active || local || subpass ? 1.F : .72F);
        const float width = (active ? 2.9F : local || subpass ? 2.1F : 1.5F) * dpi;
        const auto stroke = [&](ImU32 paint, float thickness) {
            draw.AddBezierCubic(curve.from, curve.fromControl, curve.toControl, curve.to, paint, thickness);
        };
        if (active || local || subpass) stroke(ink(tone, .21F), width + 3 * dpi);
        stroke(color, width);
        const auto p = curve.at(.5F), before = curve.at(.45F);
        const float dx = p.x - before.x, dy = p.y - before.y;
        const float length = std::hypot(dx, dy);
        if (length < .45F * dpi) return;
        const float factor = std::min(4.F * dpi, 3.F * length) / length;
        const float x = dx * factor, y = dy * factor;
        draw.AddTriangleFilled({p.x + x, p.y + y}, {p.x - x + y, p.y - y - x}, {p.x - x - y, p.y - y + x}, color);
        if (local || subpass) {
            const auto mark = curve.at(.22F);
            if (local) draw.AddCircleFilled(mark, 3.F * dpi, color);
            else draw.AddLine({mark.x + y, mark.y - x}, {mark.x - y, mark.y + x}, color, 2 * dpi);
        }
    }

    void ports(const std::vector<NodeGraphPort>& ports, NodeGraphRect box, bool output, ImVec4 tone) const {
        const auto r = camera.rect(box);
        const float font = std::round(std::max(9.F * dpi, 12.F * k));
        const float radius = std::min(4.F * k, 5.F * dpi);
        for (std::size_t j = 0; j < ports.size(); ++j) {
            const auto& port = ports[j];
            const ImVec2 p{output ? r.max.x : r.min.x, camera.origin.y + portY(box, j) * k};
            if (p.y + row * k < camera.viewport.min.y || p.y - row * k > camera.viewport.max.y) continue;
            const bool selected = hit.port == &port ||
                (port.resource != noGraphId && port.resource == state.selectedResource);
            const bool matched = matches(port.label, state.search);
            const auto color = ink(matched ? theme.warning : selected ? theme.text : tone);
            draw.AddCircleFilled(p, radius, color);
            if (!output && radius >= 1.7F) draw.AddCircleFilled(p, radius * .55F, ink(theme.surface));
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
        const bool selected = state.selectedNode == node.id, hovered = hit.node == i;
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
        ports(node.inputs, box, false, tone);
        ports(node.outputs, box, true, tone);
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
                                     ImGuiButtonFlags_MouseButtonRight);
    if (!ImGui::IsItemVisible()) return state;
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
        return state;
    }
    if (graph.nodes.empty() || size.x <= 3 * metrics.padding || size.y <= 3 * metrics.padding) {
        message(graph.nodes.empty() ? "No nodes" : "Expand the canvas");
        return state;
    }

    auto next = state;
    const auto clampPan = [](float p) { return std::isfinite(p) ? std::clamp(p, -maxPan, maxPan) : 0.F; };
    next.zoom = std::isfinite(next.zoom) ? std::clamp(next.zoom, minZoom, maxZoom) : 1.F;
    next.panX = clampPan(next.panX);
    next.panY = clampPan(next.panY);
    focus(next, data, graph, size, dpi);
    const auto& io = ImGui::GetIO();
    const bool hovered = ImGui::IsItemHovered();
    const bool panning = ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle) ||
                                                   ImGui::IsMouseDragging(ImGuiMouseButton_Right));
    if (ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY) && hovered && std::isfinite(io.MouseWheel) && io.MouseWheel != 0) {
        const auto pivot = center(viewport);
        const float zoom = std::clamp(next.zoom * std::pow(1.18F, io.MouseWheel), minZoom, maxZoom);
        const float ratio = zoom / next.zoom;
        next.panX += ((io.MousePos.x - pivot.x) / dpi - next.panX) * (1.F - ratio);
        next.panY += ((io.MousePos.y - pivot.y) / dpi - next.panY) * (1.F - ratio);
        next.zoom = zoom;
    }
    if (panning) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        next.panX += io.MouseDelta.x / dpi;
        next.panY += io.MouseDelta.y / dpi;
    }
    next.panX = clampPan(next.panX);
    next.panY = clampPan(next.panY);
    Camera camera(viewport, dpi, next);
    Hit hit = hovered && !panning ? pick(io.MousePos, camera, data, graph) : Hit{};
    if (ImGui::IsItemClicked() && !panning) {
        select(next, data, hit);
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            next.focus = hit.node == missing && hit.edge == missing ? GraphFocus::FitAll : GraphFocus::Selected;
            focus(next, data, graph, size, dpi);
            camera = Camera(viewport, dpi, next);
            hit = {};
        }
    }

    draw.PushClipRect(viewport.min, viewport.max, true);
    const Painter painter{draw, camera, next, hit};
    painter.background();
    for (std::size_t i = 0; i < data.groups.size(); ++i) painter.group(data.groups[i], graph.groups[i]);
    for (std::size_t i = 0; i < data.edges.size(); ++i) painter.edge(data.edges[i], graph.edges[i], i);
    for (std::size_t i = 0; i < data.nodes.size(); ++i) painter.node(data.nodes[i], graph.nodes[i], i);
    draw.AddRect(viewport.min, viewport.max, ink(painter.theme.border));
    draw.PopClipRect();

    if (hit.node != missing || hit.edge != missing) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && !ImGui::IsItemActive()) {
        if (hit.node != missing) {
            const auto& node = data.nodes[hit.node];
            if (hit.port) ImGui::SetTooltip("%s\n%s    %s", node.title.c_str(), hit.output ? "Output" : "Input",
                                            hit.port->label.c_str());
            else ImGui::SetTooltip("%s\n%s    %s", node.title.c_str(), node.type.c_str(), node.badge.c_str());
        } else if (hit.edge != missing) {
            const auto& edge = data.edges[hit.edge];
            const auto title = [&](NodeGraphId node) {
                return std::find_if(data.nodes.begin(), data.nodes.end(),
                    [=](const auto& n) { return n.id == node; })->title.c_str();
            };
            ImGui::SetTooltip("%s\n%s -> %s", wireStyle(edge.style).label, title(edge.from), title(edge.to));
        }
    }
    proposeEdit(hooks, data, graph, camera, hit);
    return next;
}

} // namespace azurerender::ui
