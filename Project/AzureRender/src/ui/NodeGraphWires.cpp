#include "NodeGraphWires.hpp"

#include <algorithm>
#include <functional>
#include <numeric>
#include <queue>
#include <tuple>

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
    void place(NodeGraphWire& wire) {
        constexpr float reach = 36;
        std::size_t lane = spans_.size();
        if (!spans_.empty() && spans_.top().first < wire.to.x - reach) {
            lane = spans_.top().second;
            spans_.pop();
        }
        spans_.emplace(wire.from.x + reach, lane);
        const auto height = feedbackLift * .35F - static_cast<float>(lane) * 17.F;
        const float shoulder = std::min(reach, 25.F + 3.F * static_cast<float>(lane));
        wire.fromControl = {wire.from.x + shoulder, height};
        wire.toControl = {wire.to.x - shoulder, height};
    }
private:
    using Span = std::pair<float, std::size_t>;
    std::priority_queue<Span, std::vector<Span>, std::greater<Span>> spans_;
};
} // namespace

void route(NodeGraphLayout& graph, const std::vector<NodeGraphEdge>& edges) {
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
                returns.place(wire);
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
