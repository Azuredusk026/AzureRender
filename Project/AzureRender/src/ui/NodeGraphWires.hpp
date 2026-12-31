#pragma once

#include "NodeGraphCanvas.hpp"
#include <utility>

namespace azurerender::ui::wires {
inline constexpr float feedbackLift = 76;

inline bool pinPair(const NodeGraphEdge& edge) {
    return edge.input != noGraphId && edge.resource != noGraphId;
}

std::pair<NodeGraphWire, NodeGraphWire> turns(const NodeGraphWire&);
void route(NodeGraphLayout&, const std::vector<NodeGraphEdge>&, bool manual = false);
bool closesCycle(const std::vector<NodeGraphEdge>&, NodeGraphId from, NodeGraphId to);
NodeGraphWire preview(ImVec2 source, ImVec2 target, float scale,
                      NodeGraphRect viewport, NodeGraphRect from, NodeGraphRect to, bool targetOutput = false);
void dashed(ImDrawList&, const NodeGraphWire&, ImU32 color, float dpi);
} // namespace azurerender::ui::wires
