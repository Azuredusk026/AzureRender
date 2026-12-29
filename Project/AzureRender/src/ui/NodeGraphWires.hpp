#pragma once

#include "NodeGraphCanvas.hpp"
#include <utility>

namespace azurerender::ui::wires {
inline constexpr float feedbackLift = 76;

inline bool pinPair(const NodeGraphEdge& edge) {
    return edge.input != noGraphId && edge.resource != noGraphId;
}

std::pair<NodeGraphWire, NodeGraphWire> turns(const NodeGraphWire&);
void route(NodeGraphLayout&, const std::vector<NodeGraphEdge>&);
} // namespace azurerender::ui::wires
