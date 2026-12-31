#include "ui/NodeGraphCanvas.hpp"
#include "ui/NodeGraphWires.hpp"
#include "ui/TelemetryPlots.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender::ui;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void reject(const NodeGraphViewData& graph, const char* message) {
    try {
        (void)NodeGraphCanvas::layout(graph);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

bool separate(NodeGraphRect a, NodeGraphRect b) {
    return a.max.x < b.min.x || b.max.x < a.min.x || a.max.y < b.min.y || b.max.y < a.min.y;
}

bool surrounds(NodeGraphRect outer, NodeGraphRect inner) {
    return outer.min.x < inner.min.x && outer.min.y < inner.min.y &&
           outer.max.x > inner.max.x && outer.max.y > inner.max.y;
}

bool same(ImVec2 a, ImVec2 b) { return a.x == b.x && a.y == b.y; }

NodeGraphViewData material() {
    return {{{0, "Texture", "Sampler", "0.14 ms", GraphTone::Violet, {}, {{0, "Base Color"}}},
             {7, "Mix", "Function", "0.05 ms", GraphTone::Amber, {{0, "Base Color"}}, {{4, "Result"}}}},
            {}, {{11, 0, 7, 0, GraphEdgeStyle::RAW}}};
}

NodeGraphViewData sharedRows() {
    return {{{0, "A", "Pass", {}, GraphTone::Accent, {{1, "X"}}, {{2, "Y"}}},
             {1, "B", "Pass", {}, GraphTone::Accent, {{2, "Y"}}, {{1, "X"}}}},
            {}, {{36, 0, 1, 2, GraphEdgeStyle::RAW}, {17, 0, 1, 1, GraphEdgeStyle::WAR}}};
}

NodeGraphViewData longPipeline() {
    NodeGraphViewData chain;
    for (NodeGraphId n = 0; n < 2048; ++n) {
        chain.nodes.push_back({n, "Stage"});
        if (n) chain.edges.push_back({n, n - 1, n});
    }
    return chain;
}

NodeGraphViewData grouped() {
    NodeGraphViewData data;
    data.nodes = {{11, "Producer"}, {12, "Consumer B"}, {4, "Consumer A"}, {0, "Source"},
                  {47, "Merge"}, {99, "Unused"}, {25, "Resolve"}};
    data.nodes[0].outputs = {{3, "Depth"}, {7, "Color"}};
    data.nodes[2].inputs = {{7, "Color"}};
    data.nodes[3].inputs.resize(13);
    data.groups = {{3, "Subpass", GraphTone::Violet, {11, 4}},
                   {4, "Local read", GraphTone::Amber, {0, 12}},
                   {5, "Output", GraphTone::Accent, {47}}};
    data.edges = {{0, 11, 4, 7, GraphEdgeStyle::Subpass}, {1, 0, 12, 4, GraphEdgeStyle::LocalRead},
                  {2, 12, 47, 4, GraphEdgeStyle::WAW}, {3, 4, 47, 7, GraphEdgeStyle::WAR},
                  {4, 47, 25}, {5, 11, 47, 3, GraphEdgeStyle::RAW}};
    return data;
}

void layoutContracts() {
    const auto empty = NodeGraphCanvas::layout({});
    require(empty.nodes.empty() && empty.groups.empty() && empty.edges.empty() && same(empty.size, {}),
            "Empty graph has no extent");
    const auto single = NodeGraphCanvas::layout({{{0, "Standalone"}}, {}, {}});
    require(single.size.x > 0 && single.size.y > 0 && same(single.nodes[0].min, {}) &&
            same(single.nodes[0].max, single.size), "One node fills its logical extent");

    auto graph = grouped();
    const auto a = NodeGraphCanvas::layout(graph);
    std::reverse(graph.edges.begin(), graph.edges.end());
    const auto b = NodeGraphCanvas::layout(graph);
    require(same(a.size, b.size), "Ordering the connections cannot change the extent");
    for (std::size_t n = 0; n < a.nodes.size(); ++n) {
        const auto box = a.nodes[n];
        require(same(box.min, b.nodes[n].min) && same(box.max, b.nodes[n].max), "Stable rank and lane");
        require(box.min.x >= 0 && box.min.y >= 0 && box.max.x <= a.size.x && box.max.y <= a.size.y, "Finite extent");
        for (std::size_t m = n + 1; m < a.nodes.size(); ++m)
            require(separate(box, a.nodes[m]), "Cards never overlap");
        for (std::size_t g = 0; g < a.groups.size(); ++g) {
            const auto& members = graph.groups[g].members;
            const bool member = std::find(members.begin(), members.end(), graph.nodes[n].id) != members.end();
            require(member ? surrounds(a.groups[g], box) : separate(a.groups[g], box), "Exclusive group frame");
        }
    }
    require(a.groups[0].min.x == a.groups[1].min.x && a.groups[0].max.y < a.groups[1].min.y,
            "Variable heights in parallel groups");
    require(a.groups[1].max.x < a.groups[2].min.x && a.groups[2].max.x < a.nodes[6].min.x,
            "Join follows every incoming block");
    require(a.nodes[3].max.x < a.nodes[1].min.x &&
            a.nodes[1].min.x - a.nodes[3].max.x < a.groups[2].min.x - a.groups[1].max.x,
            "Member order wins over declaration order and stays compact");
    require(a.edges[0].from.x == a.nodes[0].max.x && a.edges[0].to.x == a.nodes[2].min.x &&
            a.edges[0].from.y > a.edges[5].from.y, "Resource ID resolves the correct output port");

    auto alias = material();
    alias.nodes[0].inputs = {{1, "Previous"}};
    alias.nodes[1].inputs.clear();
    alias.nodes[1].outputs = {{0, "Base"}, {1, "Previous"}};
    alias.edges[0].style = GraphEdgeStyle::WAW;
    alias.edges.push_back({12, 0, 7, 1, GraphEdgeStyle::WAR});
    const auto writes = NodeGraphCanvas::layout(alias);
    require(writes.edges[0].from.y == writes.edges[1].from.y && writes.edges[0].to.y < writes.edges[1].to.y,
            "Write hazards stay aligned with their distinct resource rows");

    const auto ranked = NodeGraphCanvas::layout(longPipeline());
    require(ranked.nodes.front().max.x < ranked.nodes.back().min.x, "Iterative ranking for long pipelines");
}

void wireContracts() {
    auto graph = sharedRows();
    const auto a = NodeGraphCanvas::layout(graph);
    require(same(a.edges[0].from, a.edges[1].from) && same(a.edges[0].to, a.edges[1].to),
            "RAW and WAR keep their shared row anchors");
    require(a.edges[0].at(.5F).y - a.edges[1].at(.5F).y > 10, "Distinct targets in edge ID order");
    std::reverse(graph.edges.begin(), graph.edges.end());
    const auto b = NodeGraphCanvas::layout(graph);
    for (std::size_t i = 0; i < a.edges.size(); ++i)
        require(same(a.edges[i].at(.5F), b.edges[1 - i].at(.5F)), "Wire routing is stable under reordering");

    for (NodeGraphId i = 0; i < 8; ++i) {
        graph.edges.push_back({100 + i, 0, 1});
        graph.edges.push_back({200 + i, 1, 0, noGraphId, GraphEdgeStyle::Explicit, true});
    }
    const auto busy = NodeGraphCanvas::layout(graph);
    for (const auto& wire : busy.edges) {
        const auto box = wire.bounds();
        require(box.min.y >= 0 && box.max.y <= busy.size.y, "Fit includes offset curves and return arcs");
    }
    require(!same(busy.edges[3].at(.5F), busy.edges[5].at(.5F)), "Return arcs have distinct control points");
}

NodeGraphViewData returnGraph() {
    return {{{7, "Step", "State", {}, GraphTone::Violet,
              {{1, "Start"}, {2, "Retry"}}, {{3, "Again"}, {4, "Repeat"}}}},
            {}, {{42, 7, 7, 4, GraphEdgeStyle::Explicit, true, 2},
                 {21, 7, 7, 3, GraphEdgeStyle::Explicit, true, 1}}};
}

void returnContracts() {
    const NodeGraphRect source{{380, 90}, {620, 210}}, target{{50, 84}, {290, 204}};
    for (const auto& pane : {NodeGraphRect{{0,0},{700,220}}, NodeGraphRect{{0,78},{700,300}}}) {
        const auto sameSide=wires::preview({290,160},{620,160},1.F,pane,target,source,true);
        require(sameSide.pinReturn && sameSide.at(.9F).x>620,"Output-to-output rejection covered the port label");
        const auto path=wires::preview({620,160},{50,166},1.F,pane,source,target);
        require(path.pinReturn && path.at(.5F).y>pane.min.y && path.at(.5F).y<pane.max.y,
                "Reversed preview should turn within the viewport");
        for (int i=1;i<100;++i) {
            const auto p=path.at(i*.01F);
            for (const auto& rect:{source,target})
                require(p.x<rect.min.x || p.x>rect.max.x || p.y<rect.min.y || p.y>rect.max.y,
                        "Reversed preview crossed a card");
        }
    }
    auto graph = returnGraph();
    const auto view = NodeGraphCanvas::layout(graph);
    const auto card = view.nodes.front();
    const auto lower = view.edges.front(), upper = view.edges.back();
    require(lower.from.x == card.max.x && lower.to.x == card.min.x &&
            lower.from.y == lower.to.y && lower.from.y > upper.from.y && lower.to.y > upper.to.y,
            "Return wires must terminate at the selected rows");
    require(lower.at(.5F).y != upper.at(.5F).y, "Return lanes overlap");
    for (const auto& wire : view.edges) {
        const auto box = wire.bounds();
        require(box.min.x >= 0 && box.min.y >= 0 && box.max.x <= view.size.x && box.max.y <= view.size.y,
                "Fit clipped an outer return bend");
        for (int sample = 1; sample < 100; ++sample) {
            const auto point = wire.at(sample * .01F);
            require(point.x < card.min.x || point.x > card.max.x || point.y < card.min.y,
                    "Return curve crossed its own card");
        }
    }
    std::reverse(graph.edges.begin(), graph.edges.end());
    const auto other = NodeGraphCanvas::layout(graph);
    require(same(lower.at(.5F), other.edges.back().at(.5F)), "Return lanes depend on enumeration");
}

void invalidContracts() {
    auto graph = material();
    graph.nodes[1].id = 0;
    reject(graph, "Duplicate node");
    graph = material();
    graph.edges[0].to = 2;
    reject(graph, "Unresolved endpoint");
    graph = material();
    graph.edges.push_back({11, 0, 7});
    reject(graph, "Duplicate connection");
    graph = material();
    graph.edges.push_back({12, 7, 0});
    reject(graph, "Unmarked cycle");
    graph.edges.back().feedback = true;
    const auto loop = NodeGraphCanvas::layout(graph);
    require(loop.edges.size() == 2 && loop.edges[1].from.y == loop.nodes[1].min.y &&
            loop.edges[1].to.y == loop.nodes[0].min.y && loop.nodes[0].min.y > 0,
            "Fit includes an upper margin for marked state-machine return arcs");
    graph = material();
    graph.groups = {{0, "Empty"}};
    reject(graph, "Empty group");
    graph.groups[0].members = {7, 0};
    reject(graph, "Connection contradicts ordered members");
    graph = grouped();
    graph.groups[0].members.push_back(12);
    reject(graph, "Multiple group ownership");
    graph = grouped();
    graph.edges.push_back({6, 47, 11});
    reject(graph, "Cycle after group contraction");
}

// Drive the public ImGui input queue. Draw returns proposals, so the owner chooses when to apply them.
struct Fixture {
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 center;
    NodeGraphViewData data = material();
    NodeGraphCanvasState state;
    NodeGraphEditHooks hooks;

    Fixture() {
        io.IniFilename = nullptr;
        io.DisplaySize = {1280, 900};
        io.DeltaTime = 1.F / 60;
        io.ConfigInputTrickleEventQueue = false;
        unsigned char* pixels = nullptr;
        int width = 0, height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        io.Fonts->SetTexID(1);
    }

    void frame() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({5, 5});
        ImGui::SetNextWindowSize({1150, 835});
        ImGui::Begin("Graph fixture", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const auto original = state;
        auto next = NodeGraphCanvas::draw("##canvas", data, state, {980, 380}, hooks);
        require(original == state, "Drawing cannot mutate the caller's state");
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        require(b.x - a.x == 980 && b.y - a.y == 380, "Canvas is observable as one item");
        center = {(a.x + b.x) * .5F, (a.y + b.y) * .5F};
        state = next;
        telemetryPlot("Frame", std::vector<float>(180, 2.4F));
        telemetryPlot("Local", {NAN, 1, 2, INFINITY, 3}, GraphTone::Violet);
        telemetryPlot("Waiting", {}, GraphTone::Neutral);
        telemetryBar("Long name with % formatting", 2.F, 1.F);
        telemetryBar("Unavailable", NAN, 0);
        ImGui::End();
        ImGui::Render();
        const auto& draw = *ImGui::GetDrawData();
        require(draw.TotalVtxCount > 0, "Canvas produced draw data");
        for (const auto* list : draw.CmdLists)
            for (const auto& vertex : list->VtxBuffer)
                require(std::isfinite(vertex.pos.x) && std::isfinite(vertex.pos.y), "Finite canvas and plot geometry");
    }

    ImVec2 project(ImVec2 p) const {
        const float dpi = ImGui::GetStyle().FontScaleDpi;
        return {center.x + (state.panX + p.x * state.zoom) * dpi, center.y + (state.panY + p.y * state.zoom) * dpi};
    }
    bool markerAt(ImVec2 logical) const {
        const auto point = project(logical);
        const auto color = ImGui::GetColorU32(graphColor(GraphTone::Accent));
        for (const auto* list : ImGui::GetDrawData()->CmdLists)
            for (const auto& v : list->VtxBuffer)
                if (v.col == color && std::abs(v.pos.x - point.x) < .1F && std::abs(v.pos.y - point.y) < .1F)
                    return true;
        return false;
    }
    void move(ImVec2 p) { io.AddMousePosEvent(p.x, p.y); frame(); }
    void button(int index, bool down) { io.AddMouseButtonEvent(index, down); frame(); }
    void click(ImVec2 p) { move(p); button(0, true); button(0, false); }
    void key(ImGuiKey k) { io.AddKeyEvent(k, true); frame(); io.AddKeyEvent(k, false); frame(); }
    void drag(ImVec2 start, ImVec2 end) { move(start); button(0,true); move(end); button(0,false); }
};

void editableGraph() {
    ImGui::GetStyle().FontScaleDpi = 1.F;
    Fixture ui;
    auto& data = ui.data;
    auto& state = ui.state;
    auto& hooks = ui.hooks;
    using Kind = GraphPortKind;
    using Mode = NodeGraphDrag::Mode;
    data.nodes[0].inputs = {{6, "Retry", Kind::Flow}};
    data.nodes[0].outputs[0].kind = Kind::Flow;
    data.nodes[1].inputs[0].kind = Kind::Flow;
    data.nodes[1].outputs[0].kind = Kind::Flow;
    data.nodes[1].inputs.push_back({8, "Gain", Kind::Number});
    data.nodes[0].position = ImVec2{-320,-60};
    data.nodes[1].position = ImVec2{60,-60};
    const auto layout = NodeGraphCanvas::layout(data);
    require(layout.origin.x == -320 && layout.size.x == 618, "Manual positions keep a stable logical origin");
    int connections = 0, moves = 0, breaks = 0;
    NodeGraphPlacements placed;
    ImVec2 menu{};
    bool preview = false, snapped = false, blocked = false;
    hooks.connect = [&](auto, auto, auto, auto) { ++connections; };
    hooks.arrange = [&](const NodeGraphPlacements& positions) { placed = positions; ++moves; };
    hooks.disconnect = [&](auto id) { require(id == 11, "Wrong disconnect target"); ++breaks; };
    hooks.observe = [&](GraphPart part, NodeGraphId, NodeGraphId, ImVec2 p) {
        if (part == GraphPart::Preview) preview = true;
        if (part == GraphPart::Snap) snapped = true;
        if (part == GraphPart::Rejected) blocked = true;
        if (part == GraphPart::Disconnect) menu = p;
    };
    ui.frame();
    const auto fit = state;
    const auto wire = layout.edges.front();
    const auto out = ui.project(wire.from), in = ui.project(wire.to), mid = ui.project(wire.at(.5F));
    const auto begin = [&](ImVec2 from, ImVec2 to) { ui.move(from); ui.button(0,true); ui.move(to); };
    begin(out, mid);
    require(preview && !snapped && state.drag.mode == Mode::Link && connections == 0, "Live link preview");
    ui.move({in.x-14, in.y});
    require(snapped && !blocked && state.drag.target == 7 && connections == 0, "Snap precedes commit");
    ui.button(0,false);
    require(connections == 1 && state.drag.mode == Mode::Idle, "One atomic drop");
    begin(out, {in.x, in.y+21});
    require(blocked && !state.drag.rejection.empty() && state.drag.input == 8, "Incompatible input feedback");
    ui.button(0,false);
    blocked = false;
    begin(ui.project({layout.nodes[1].max.x, wire.to.y}), ui.project({layout.nodes[0].min.x, wire.from.y}));
    require(blocked && state.drag.target == 0, "Reject a cycle through an existing forward edge");
    ui.button(0,false);
    hooks.validate = [](auto,auto,auto,auto) { return "Locked target"; };
    begin(out, in);
    require(state.drag.rejection == "Locked target", "Owner validation visible before release");
    ui.button(0,false);
    hooks.validate = {};
    begin(out, in); ++hooks.revision; ui.button(0,false);
    begin(out, in); ui.key(ImGuiKey_Escape); ui.button(0,false);
    ui.drag(out, {2,2});
    require(connections == 1, "Invalid, stale, cancelled and outside drops must be inert");
    int checks=0;
    hooks.validate=[&](auto,auto,auto,auto) { return ++checks==1 ? "" : "No longer available"; };
    begin(out,in);
    ui.frame();
    ui.frame();
    require(checks==1, "Stationary hover revalidated an unchanged document");
    ui.button(0,false);
    require(checks==2 && connections==1, "Drop skipped revalidation");
    hooks.validate={};

    ui.drag(ui.project({-350,-90}), ui.project({330,72}));
    require(state.selection == std::vector<NodeGraphId>{0,7}, "Marquee selects both nodes");
    const auto head = ui.project({-245,-40});
    begin(head, {head.x+33,head.y-18});
    require(moves == 0 && state.drag.mode == Mode::Move, "Move previews must not issue edits");
    ui.button(0,false);
    require(moves == 1 && placed.size() == 2 && same(placed[0].second,{-287,-78}) &&
            same(placed[1].second,{93,-78}), "Group move submitted once, preserving spacing");
    ui.click(ui.project({140,-40}));
    require(state.selectedNode==7 && state.selection.empty() && moves==1,
            "A click inside the marquee should return to single selection without a move");
    ui.click(mid);
    ui.move({ui.center.x,ui.center.y+210});
    ui.key(ImGuiKey_Delete);
    require(breaks == 1 && state.selection.empty(), "Delete disconnects the selected edge");
    ui.move(mid); ui.button(1,true); ui.button(1,false); ui.frame();
    require(menu.x > 0 && menu.y > 0, "Context menu opened on right release");
    ui.click(menu); ui.frame();
    require(breaks == 2, "Context action disconnects once");
    ui.move(mid); ui.button(1,true); ui.move({mid.x+45, mid.y+15}); ui.button(1,false);
    require(state.contextEdge == noGraphId && state.panX != fit.panX, "Right drag must never open a menu");
    ui.key(ImGuiKey_F);
    require(state.panX == fit.panX && state.panY == fit.panY && state.zoom == fit.zoom, "F frames manual bounds");
    data.edges.front().removable = false;
    ui.click(mid); ui.key(ImGuiKey_Delete);
    require(breaks == 2, "A required edge is protected");
    data.edges.front().removable = true;
    data.edges.push_back({15,0,7,0,GraphEdgeStyle::Explicit,false,0});
    int batches = 0;
    hooks.disconnectMany = [&](const auto& ids) {
        require(ids == std::vector<NodeGraphId>{11,15}, "Wrong incident edges"); ++batches;
    };
    ui.io.AddKeyEvent(ImGuiMod_Alt, true); ui.click(out); ui.io.AddKeyEvent(ImGuiMod_Alt, false);
    require(batches == 1 && breaks == 2, "Fan-out removal is one transaction");
    ui.click(head); ui.click(head);
    require(state.selectedNode == 0 && state.zoom > fit.zoom &&
            std::abs(ui.project({-201,-20.5F}).x-ui.center.x) < 1, "Double click focuses a node");
    state.focus = GraphFocus::FitAll;
    ui.frame();
    begin(out, in);
    ui.data.nodes.clear(); ui.data.edges.clear(); ui.frame();
    require(state.drag.mode == Mode::Idle, "An empty view drops its gesture");
    ui.button(0,false);
}

void interactions() {
    Fixture ui;
    const auto graph = NodeGraphCanvas::layout(ui.data);
    const auto& wire = graph.edges.front();
    ui.frame();
    require(ui.state.focus == GraphFocus::None && ui.state.zoom == 1, "Fit is consumed once");
    const auto node = ui.project({80, 10});
    ui.click(node);
    require(ui.state.selectedNode == 0 && ui.state.selectedEdge == noGraphId, "ID zero is selectable");
    ui.click(ui.project(wire.from));
    require(ui.state.selectedResource == 0 && ui.state.selectedNode == noGraphId, "Port chooses resource");
    const auto mid = ui.project({(wire.from.x + wire.to.x) / 2, (wire.from.y + wire.to.y) / 2});
    ui.click(mid);
    require(ui.state.selectedEdge == 11 && ui.state.selectedResource == noGraphId, "Curve chooses edge");
    ui.click({ui.center.x, ui.center.y - 150});
    require(ui.state.selectedEdge == noGraphId, "Background clears selection");

    bool connected = false, moved = false, disconnected = false;
    ui.hooks.connect = [&](auto a, auto out, auto b, auto in) { connected = a == 0 && b == 7 && out == 0 && in == 0; };
    ui.hooks.move = [&](auto id, ImVec2 delta) { moved = id == 0 && delta.x == 30 && delta.y == 20; };
    ui.hooks.disconnect = [&](auto id) { disconnected = id == 11; };
    ui.move(ui.project(wire.from)); ui.button(0, true); ui.move(ui.project(wire.to)); ui.button(0, false);
    ui.move(node); ui.button(0, true); ui.move({node.x + 30, node.y + 20}); ui.button(0, false);
    ui.io.AddKeyEvent(ImGuiMod_Alt, true); ui.click(mid); ui.io.AddKeyEvent(ImGuiMod_Alt, false);
    require(connected && moved && disconnected && ui.data.edges.size() == 1, "Editing hooks only propose operations");
    connected = disconnected = false;
    const auto input = ui.project(wire.to);
    ui.move(ui.project(wire.from)); ui.button(0, true);
    ui.move({input.x - 13, input.y}); ui.button(0, false);
    require(connected, "A near miss just outside an input must snap to it");
    ui.io.AddKeyEvent(ImGuiMod_Alt, true); ui.click(input); ui.io.AddKeyEvent(ImGuiMod_Alt, false);
    require(disconnected, "Alt-click on the input pin must disconnect its wire");

    ui.move(node);
    ui.io.AddMouseWheelEvent(0, 1);
    ui.frame();
    const auto pivot = ui.project({80, 10});
    require(ui.state.zoom > 1 && std::abs(pivot.x - node.x) < 1 && std::abs(pivot.y - node.y) < 1,
            "Wheel zoom keeps the pointer anchored");
    for (const int button : {ImGuiMouseButton_Middle, ImGuiMouseButton_Right}) {
        const auto before = ui.state;
        ui.move(ui.center); ui.button(button, true);
        ui.move({ui.center.x + 35, ui.center.y - 15}); ui.button(button, false);
        require(std::abs(ui.state.panX - before.panX - 35) < .01F &&
                std::abs(ui.state.panY - before.panY + 15) < .01F, "Middle and right drag translate the canvas");
    }

    ui.state.search = "miX";
    ui.state.focus = GraphFocus::Search;
    ui.frame();
    const auto& target = graph.nodes[1];
    require(std::abs(ui.project({(target.min.x + target.max.x) / 2, 0}).x - ui.center.x) < .1F,
            "Case insensitive title focus");
    ui.state.search = "BASE COLOR";
    ui.state.focus = GraphFocus::Search;
    ui.frame();
    const auto found = ui.state.panX;
    ui.state.panX = 0;
    ui.state.selectedNode = 0;
    ui.state.focus = GraphFocus::Selected;
    ui.frame();
    require(ui.state.panX == found && found < 0, "Port name and selected node can locate the same card");
    ui.state = {};
    ui.data = {};
    ui.frame();
    require(ui.state.focus == GraphFocus::FitAll, "An empty graph retains the pending fit");
    ui.hooks = {};
    ui.data = sharedRows();
    ui.frame();
    const auto routes = NodeGraphCanvas::layout(ui.data);
    for (std::size_t i = 0; i < ui.data.edges.size(); ++i) {
        ui.click(ui.project(routes.edges[i].at(.5F)));
        require(ui.state.selectedEdge == ui.data.edges[i].id, "Each shared-row curve is individually selectable");
    }
    ui.state = {};
    ui.data = returnGraph();
    ui.frame();
    const auto loops = NodeGraphCanvas::layout(ui.data);
    for (std::size_t i = 0; i < ui.data.edges.size(); ++i) {
        ui.click(ui.project(loops.edges[i].at(.5F)));
        require(ui.state.selectedEdge == ui.data.edges[i].id, "Return lane selection");
    }
    ui.click(ui.project(loops.edges.front().at(.125F)));
    require(ui.state.selectedEdge == ui.data.edges.front().id, "Hit test did not follow the return bend");
    ui.state = {};
    ui.data = grouped();
    ui.data.nodes[0].title = "long-input-node-name-with-an-identifiable-suffix";
    ui.data.nodes[2].title = "long-input-node-name-with-another-distinct-identifier";
    for (float dpi : {.75F, 1.F, 1.5F, 2.F, 3.F}) {
        ImGui::GetStyle().FontScaleDpi = dpi;
        ui.state.focus = GraphFocus::FitAll;
        ui.frame();
        const auto end = ui.project(NodeGraphCanvas::layout(ui.data).size);
        require(end.x <= ui.center.x + 490 && end.y <= ui.center.y + 190, "Fit respects DPI and viewport");
    }
    ui.data = longPipeline();
    const auto chain = NodeGraphCanvas::layout(ui.data);
    for (float dpi : {1.F, 3.F}) {
        ImGui::GetStyle().FontScaleDpi = dpi;
        ui.state = {};
        ui.frame();
        const auto start = ui.project(chain.nodes.front().min);
        const auto end = ui.project(chain.nodes.back().max);
        require(start.x > ui.center.x - 490 && end.x < ui.center.x + 490 && end.x - start.x > 890 &&
                start.y > ui.center.y - 190 && end.y < ui.center.y + 190, "Fit shows both ends of a 2048-node chain");
        require(ui.markerAt(chain.nodes.front().min) && ui.markerAt(chain.nodes.back().min),
                "Both endpoint markers appear in the draw list");
        const auto fitted = ui.state;
        ui.frame();
        require(ui.state == fitted, "The next frame keeps the long-chain zoom");
    }
}

} // namespace

int main() {
    try {
        layoutContracts();
        wireContracts();
        invalidContracts();
        returnContracts();
        ImGui::CreateContext();
        interactions();
        editableGraph();
        ImGui::DestroyContext();
        std::cout << "Node graph layout, navigation, selection, edit hooks and telemetry passed\n";
        return 0;
    } catch (const std::exception& error) {
        if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
        std::cerr << error.what() << '\n';
        return 1;
    }
}
