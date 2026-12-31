#pragma once
#include "GraphPreview.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include "editor/plugins/EditorPluginUi.hpp"

namespace azurerender::animator_graph {
struct GraphCanvas {
    // Node 0 denotes Entry, 1 denotes Any State. Edge 0 is the entry arrow.
    static constexpr ui::NodeGraphId firstState = 2;
    ui::NodeGraphViewData data;
    std::vector<EdgeRef> edges;
    ui::NodeGraphId active = ui::noGraphId;
    GraphCanvas(const Json& graph, const LayerClock* clock, const Json& positions = Json::object());
    void draw(const EditorPanelUi&, ui::NodeGraphCanvasState&, const ui::NodeGraphEditHooks&,
              const LayerClock* clock) const;
};
}
