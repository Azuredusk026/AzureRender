#include "NodeGraphWires.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>
#include <queue>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace azurerender::ui {
ImVec2 NodeGraphWire::at(float t) const {
    if (pinReturn) {
        const auto [rise, fall] = wires::turns(*this);
        if (t < .25F) return rise.at(t * 4.F);
        if (t > .75F) return fall.at((t - .75F) * 4.F);
        return {rise.to.x + (fall.from.x - rise.to.x) * (2.F * t - .5F), rise.to.y};
    }
    const float s = 1.F - t, p = s * s * s, q = 3 * s * s * t, r = 3 * s * t * t, u = t * t * t;
    return {from.x * p + fromControl.x * q + toControl.x * r + to.x * u,
            from.y * p + fromControl.y * q + toControl.y * r + to.y * u};
}

NodeGraphRect NodeGraphWire::bounds() const {
    const auto x = std::minmax({from.x, fromControl.x, toControl.x, to.x});
    const auto y = std::minmax({from.y, fromControl.y, toControl.y, to.y});
    return {{x.first, y.first}, {x.second, y.second}};
}

namespace wires {
bool closesCycle(const std::vector<NodeGraphEdge>& edges, NodeGraphId from, NodeGraphId to) {
    // A feedback flag only describes the layout. Return arcs still carry flow.
    std::unordered_multimap<NodeGraphId, NodeGraphId> next;
    for (const auto& edge : edges) next.emplace(edge.from, edge.to);
    std::vector<NodeGraphId> pending{to};
    std::unordered_set<NodeGraphId> seen;
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (id == from) return true;
        if (!seen.insert(id).second) continue;
        const auto range = next.equal_range(id);
        for (auto it = range.first; it != range.second; ++it) pending.push_back(it->second);
    }
    return false;
}

NodeGraphWire preview(ImVec2 source, ImVec2 target, float scale,
                      NodeGraphRect viewport, NodeGraphRect from, NodeGraphRect to, bool targetOutput) {
    // A single backwards cubic folds through both pin captions. Reuse the
    // directed return bends, preferring a gap or the nearest visible side.
    if (targetOutput || (target.x < source.x && (to.max.x > to.min.x || target.x < from.min.x))) {
        const float pad = 24.F * scale;
        const float gapStart = std::min(from.max.y, to.max.y);
        const float gapEnd = std::max(from.min.y, to.min.y);
        const float above = std::min(from.min.y, to.min.y) - pad;
        const float below = std::max(from.max.y, to.max.y) + pad;
        const bool topFits = above >= viewport.min.y + 2.F;
        const bool bottomFits = below <= viewport.max.y - 2.F;
        const bool top = topFits != bottomFits ? topFits : source.y + target.y < above + below;
        const float lane = gapEnd - gapStart >= pad ? (gapStart + gapEnd) * .5F : top ? above : below;
        const float y = std::clamp(lane, viewport.min.y + 2.F, viewport.max.y - 2.F);
        const float a = std::min(source.x + pad, viewport.max.x - 1.F);
        const float b = targetOutput ? std::min(target.x + pad, viewport.max.x - 1.F)
                                     : std::max(target.x - pad, viewport.min.x + 1.F);
        return {source, target, {a, y}, {b, y}, true};
    }
    const float reach = std::clamp(std::abs(target.x - source.x) * .45F, 24.F * scale, 220.F * scale);
    return {source, target, {source.x + reach, source.y}, {target.x - reach, target.y}};
}

void dashed(ImDrawList& draw, const NodeGraphWire& curve, ImU32 color, float dpi) {
    // Advance the pattern by screen distance, including across sample boundaries.
    const auto box = curve.bounds();
    const auto samples = static_cast<int>(std::clamp((box.max.x - box.min.x + box.max.y - box.min.y)
                                                    / (6.F * dpi), 24.F, 256.F));
    const auto steps = (samples + 3) / 4 * 4; // Include both return junctions.
    auto start = curve.from;
    float remaining = 7.F * dpi;
    bool visible = true;
    for (int i = 1; i <= steps; ++i) {
        const auto end = curve.at(static_cast<float>(i) / static_cast<float>(steps));
        float length = std::hypot(end.x - start.x, end.y - start.y);
        while (length > .001F) {
            const auto part = std::min(remaining, length);
            const auto t = part / length;
            const ImVec2 point{start.x + (end.x - start.x) * t, start.y + (end.y - start.y) * t};
            if (visible) draw.AddLine(start, point, color, 2.2F * dpi);
            start = point;
            length -= part;
            remaining -= part;
            if (remaining <= .001F) {
                visible = !visible;
                remaining = (visible ? 7.F : 4.F) * dpi;
            }
        }
        start = end;
    }
}

// Each turn leaves a side pin horizontally and joins the return lane
// horizontally. Drawing, arrow placement and picking use these same curves.
std::pair<NodeGraphWire, NodeGraphWire> turns(const NodeGraphWire& wire) {
    const auto a = wire.fromControl, b = wire.toControl;
    const ImVec2 left{(wire.from.x + a.x) * .5F, a.y}, right{(wire.to.x + b.x) * .5F, b.y};
    return {{wire.from, left, {a.x, wire.from.y}, a}, {right, wire.to, b, {b.x, wire.to.y}}};
}

namespace {
// Returns are visited by leftmost endpoint. Recycle a lane once its right
// bend clears the next span, including the two outer control corners.
class ReturnLanes {
public:
    void place(NodeGraphWire& wire, float ceiling) {
        constexpr float reach = 36;
        std::size_t lane = spans_.size();
        if (!spans_.empty() && spans_.top().first < wire.to.x - reach) {
            lane = spans_.top().second;
            spans_.pop();
        }
        spans_.emplace(wire.from.x + reach, lane);
        const auto height = ceiling - static_cast<float>(lane) * 17.F;
        const float shoulder = std::min(reach, 25.F + 3.F * static_cast<float>(lane));
        wire.fromControl = {wire.from.x + shoulder, height};
        wire.toControl = {wire.to.x - shoulder, height};
    }
private:
    using Span = std::pair<float, std::size_t>;
    std::priority_queue<Span, std::vector<Span>, std::greater<Span>> spans_;
};
} // namespace

void route(NodeGraphLayout& graph, const std::vector<NodeGraphEdge>& edges, bool manual) {
    // Read and write ports can share rows at both ends. Assign their lanes by
    // stable edge ID without reordering the caller's array.
    const auto anchors = [&](std::size_t i) {
        const auto& wire = graph.edges[i];
        if (wire.pinReturn) return std::make_tuple(true, wire.to.x, wire.from.x, 0.F, 0.F, true);
        return std::make_tuple(false, wire.from.x, wire.from.y, wire.to.x, wire.to.y, edges[i].feedback);
    };
    std::vector<std::size_t> order(edges.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [&](auto left, auto right) {
        const auto a = anchors(left), b = anchors(right);
        return a == b ? edges[left].id < edges[right].id : a < b;
    });
    ReturnLanes returns;
    float left = 0, top = 0, right = graph.size.x, bottom = graph.size.y;
    if (manual && !graph.nodes.empty()) {
        const auto first = graph.nodes.front();
        left = first.min.x; top = first.min.y; right = first.max.x; bottom = first.max.y;
        for (const auto* boxes : {&graph.nodes, &graph.groups})
            for (const auto& box : *boxes) {
                left = std::min(left, box.min.x);
                top = std::min(top, box.min.y);
                right = std::max(right, box.max.x);
                bottom = std::max(bottom, box.max.y);
            }
    }
    const float ceiling = manual ? top - feedbackLift * .65F : feedbackLift * .35F;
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
            const auto& edge = edges[order[i]];
            if (wire.pinReturn) {
                returns.place(wire, ceiling);
            } else if (edge.feedback && !pinPair(edge)) {
                wire.fromControl.y = wire.toControl.y = std::min(wire.from.y, wire.to.y) - feedbackLift - lane * spacing;
            } else {
                const float tangent = std::max(18.F, (wire.to.x - wire.from.x) * .45F);
                wire.fromControl.x += tangent;
                wire.toControl.x -= tangent;
                wire.fromControl.y += (lane - middle) * spacing;
                wire.toControl.y += (lane - middle) * spacing;
            }
            const auto box = wire.bounds();
            left = std::min(left, box.min.x);
            right = std::max(right, box.max.x);
            top = std::min(top, box.min.y);
            bottom = std::max(bottom, box.max.y);
        }
        first = end;
    }
    graph.size = {right - left, bottom - top};
    if (manual) {
        graph.origin = {left, top};
        return;
    }
    if (top >= 0 && left >= 0) return;
    const auto shift = [left, top](ImVec2& p) { p.x -= left; p.y -= top; };
    for (auto* boxes : {&graph.nodes, &graph.groups})
        for (auto& box : *boxes) {
            shift(box.min);
            shift(box.max);
        }
    for (auto& wire : graph.edges) {
        shift(wire.from);
        shift(wire.to);
        shift(wire.fromControl);
        shift(wire.toControl);
    }
}

} // namespace wires
} // namespace azurerender::ui
