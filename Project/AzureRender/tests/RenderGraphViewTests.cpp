#include "editor/workbench/RenderGraphView.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender;
using Snapshot = RenderGraphSnapshot;
using Sync = rhi::LocalReadSync;

void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

Snapshot fixture(PassGroupMode mode, Sync sync) {
    Snapshot graph;
    graph.passes.resize(5);
    graph.executionOrder = {3, 2, 0, 4};
    for (std::size_t i = 0; i < graph.executionOrder.size(); ++i) {
        auto& pass = graph.passes[graph.executionOrder[i]];
        pass.name = "Step " + std::to_string(i);
        pass.position = i;
        pass.requestedQueue = RenderGraphQueue::Graphics;
    }
    graph.resources = {{"Draw count", Snapshot::Kind::Buffer}, {"Surface", Snapshot::Kind::Image, true},
                       {"Ready", Snapshot::Kind::Logical}};
    graph.passes[3].requestedQueue = RenderGraphQueue::AsyncCompute;
    graph.passes[3].writes = {0};
    graph.passes[2].reads = {0};
    graph.passes[2].writes = {1};
    graph.passes[0].reads = {1};
    graph.passes[0].writes = {2};
    graph.passes[0].graphics = graph.passes[2].graphics = true;
    graph.passes[4].reads = {2};
    graph.groups.push_back({7, "Accumulation", mode, {2, 0},
                            {{2, 0, sync, rhi::localReadDependency(sync, 0, 1), {{1, 0, 0}}}}});
    graph.groups.push_back({8, "Culled", mode, {1}, {}});
    using D = Snapshot::Dependency;
    graph.edges = {{1, 2, D::Explicit, {}}, {3, 2, D::ReadAfterWrite, 0},
                   {2, 0, D::ReadAfterWrite, 1, sync}, {0, 4, D::ReadAfterWrite, 2}};
    return graph;
}

void verify(PassGroupMode mode, Sync sync, ui::GraphEdgeStyle expected) {
    const auto graph = fixture(mode, sync);
    const auto view = graphview::project(graph, {1.125F, 0, 0, NAN}, {});
    check(view.nodes.size() == 4 && view.nodes[0].id == 3 && view.nodes[2].id == 0,
          "Culled declarations do not change active node IDs");
    check(view.nodes[0].badge == "-- ms" && view.nodes[1].badge == "0.000 ms" &&
          view.nodes[2].badge == "1.125 ms" && view.nodes[3].badge == "-- ms", "Timing indexed by declaration");
    check(view.nodes[0].type == "AsyncCompute" && view.nodes[1].type == "Graphics" && view.nodes[3].type == "Command",
          "Execution roles remain distinct");
    check(view.groups.size() == 1 && view.groups.front().id == 7 && view.groups.front().members == graph.groups[0].members &&
          view.groups.front().label.find(graphview::synchronization(sync)) != std::string::npos, "Group identity and handoff");
    check(view.edges.size() == 3 && view.edges[1].style == expected && view.edges[1].id == 2 &&
          view.edges[1].resource == 1, "Dependency references the original snapshot edge");
    const auto camera = graphview::initialCamera(view, {480, 180});
    const auto layout = ui::NodeGraphCanvas::layout(view);
    const auto group = layout.groups.front();
    check(camera.zoom >= .55F && camera.focus == ui::GraphFocus::None &&
          std::abs(camera.panX + camera.zoom * .5F * (group.min.x + group.max.x)) < .01F &&
          90 + camera.panY + group.min.y * camera.zoom >= 11.F, "A wide graph opens at a legible group");

    const auto filtered = graphview::project(graph, {}, {false, false, false, false});
    check(filtered.groups.empty() && filtered.nodes.size() == view.nodes.size() &&
          filtered.nodes[1].inputs.empty() && filtered.nodes[1].outputs.empty() &&
          filtered.nodes[2].outputs[0].resource == 2, "Port filtering preserves active passes and logical resources");
    check(filtered.edges.size() == 1 && filtered.edges[0].id == 3 &&
          filtered.edges[0].style == ui::GraphEdgeStyle::Explicit, "Barrier overlay preserves the dependency");
    check(graphview::initialCamera({}, {}).focus == ui::GraphFocus::FitAll, "Defer framing until a snapshot is ready");
}

} // namespace

int main() {
    try {
        verify(PassGroupMode::SeparatePasses, Sync::ExternalBarrier, ui::GraphEdgeStyle::RAW);
        verify(PassGroupMode::SubpassGroup, Sync::SubpassDependency, ui::GraphEdgeStyle::Subpass);
        verify(PassGroupMode::DynamicLocalReadGroup, Sync::LocalReadByRegion, ui::GraphEdgeStyle::LocalRead);
        check(graphview::stages(VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT)
                  == "Fragment + Color output", "Complete stage union");
        check(graphview::access(0) == "None" &&
              graphview::access(VK_ACCESS_SHADER_READ_BIT | 0x80000000U) == "Shader read + 0x80000000",
              "Unknown mask bits stay observable");
        check(graphview::layoutName(VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR) == "Local read", "DRLR layout");
        std::cout << "Graph projection, stable IDs, timing, filters, dependency styles and framing passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
