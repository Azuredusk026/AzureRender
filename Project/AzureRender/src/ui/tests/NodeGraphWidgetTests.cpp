#include "ui/localization/Localization.hpp"
#include "ui/Widgets.hpp"
#include "ui/NodeGraphCanvas.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace azurerender::ui;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

bool near(ImVec2 a, ImVec2 b) {
    return std::hypot(a.x - b.x, a.y - b.y) < .01F;
}

ImVec2 itemCenter() {
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    return {(a.x + b.x) * .5F, (a.y + b.y) * .5F};
}

struct Fixture {
    ImGuiIO& io = ImGui::GetIO();
    NodeGraphViewData data;
    NodeGraphCanvasState state;
    NodeGraphEditHooks hooks;
    ImVec2 center{}, node{}, observed{};
    std::function<void()> widgets;
    std::optional<NodeGraphRect> clip;
    bool disabled = false, drawClipOnly = false;

    Fixture() {
        io.IniFilename = nullptr;
        io.DisplaySize = {1200, 850};
        io.ConfigInputTrickleEventQueue = false;
        unsigned char* pixels;
        int width, height;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        io.Fonts->SetTexID(1);
        hooks.observe = [&](GraphPart part, NodeGraphId id, NodeGraphId, ImVec2 p) {
            if (part == GraphPart::Node && id == 42) node = p;
            if (part == GraphPart::BackgroundContext || part == GraphPart::NodeContext) observed = p;
        };
        frame();
        frame();
    }

    void frame() {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({10, 10});
        ImGui::SetNextWindowSize({1100, 800});
        ImGui::Begin("Fixture", nullptr, ImGuiWindowFlags_NoDecoration);
        const auto pos = ImGui::GetCursorScreenPos();
        center = {pos.x + 400, pos.y + 200};
        if (clip) {
            if (drawClipOnly) ImGui::GetWindowDrawList()->PushClipRect(clip->min, clip->max, true);
            else ImGui::PushClipRect(clip->min, clip->max, true);
        }
        ImGui::BeginDisabled(disabled);
        state = NodeGraphCanvas::draw("graph", data, state, {800, 400}, hooks);
        ImGui::EndDisabled();
        if (clip) {
            if (drawClipOnly) ImGui::GetWindowDrawList()->PopClipRect();
            else ImGui::PopClipRect();
        }
        if (widgets) widgets();
        ImGui::End();
        ImGui::Render();
        if (!clip) check(ImGui::GetDrawData()->TotalVtxCount > 100, "Grid and controls produce geometry");
    }

    void move(ImVec2 p) { io.AddMousePosEvent(p.x, p.y); frame(); }
    void mouse(int button, bool down) { io.AddMouseButtonEvent(button, down); frame(); }
    void click(ImVec2 p, int button = 1) { move(p); mouse(button, true); mouse(button, false); }
    void key(ImGuiKey k) { io.AddKeyEvent(k, true); frame(); io.AddKeyEvent(k, false); frame(); }
};

struct LinkFixture : Fixture {
    ImVec2 output{}, input{}, wire{}, otherOutput{}, blank{}, preview{}, anchor{};
    int previews = 0;

    LinkFixture() {
        ImGui::GetStyle().FontScaleDpi = 1.5F;
        state.focus = GraphFocus::None;
        state.zoom = .5F;
        state.panX = 24;
        state.panY = -12;
        hooks.revision = 12;
        data.nodes = {{42, "Branch"}, {17, "Existing"}};
        data.nodes[0].position = ImVec2{-300, -70};
        data.nodes[0].outputs = {{8, "Option 0", GraphPortKind::Flow}, {0, "Option 1", GraphPortKind::Flow}};
        data.nodes[1].position = ImVec2{80, -49};
        data.nodes[1].inputs = {{5, "In", GraphPortKind::Flow}};
        data.nodes[1].outputs = {{0, "Next", GraphPortKind::Flow}};
        data.edges = {{21, 42, 17, 0, GraphEdgeStyle::Explicit, false, 5}};
        hooks.observe = [&](GraphPart part, NodeGraphId id, NodeGraphId pin, ImVec2 point) {
            if (part == GraphPart::Output && id == 42 && pin == 0) output = point;
            if (part == GraphPart::Input && id == 17) input = point;
            if (part == GraphPart::Output && id == 17) otherOutput = point;
            if (part == GraphPart::Node && id == 17) node = point;
            if (part == GraphPart::Wire && id == 21) wire = point;
            if (part == GraphPart::Preview) { preview = point; ++previews; }
            if (part == GraphPart::DropLinkContext && id == 42 && pin == 0) anchor = point;
        };
        frame();
        blank = {center.x + 132, center.y + 108};
    }

    void beginLink(ImVec2 end) { move(output); mouse(0, true); move(end); }
    void drop(ImVec2 end) { beginLink(end); mouse(0, false); }
};

void createFromOutput() {
    LinkFixture ui;
    std::string filter;
    const std::vector<NodeCreateEntry> types{{"line", "Dialogue", ""}, {"wait", "Wait", ""}};
    int proposals = 0;
    ui.hooks.drawDropLinkContext = [&](NodeGraphId from, NodeGraphId pin, ImVec2 pos) {
        check(from == 42 && pin == 0 && near(pos, {128, 168}), "Drop keeps the output ID and logical release point");
        if (auto type = nodeCreateMenu("create", types, filter)) {
            check(*type == "wait", "Search selects the requested node type");
            auto& created = ui.data.nodes.emplace_back();
            created.id = 99;
            created.title = *type;
            created.position = pos;
            created.inputs = {{1, "In", GraphPortKind::Flow}};
            ui.data.edges.push_back({22, from, created.id, pin, GraphEdgeStyle::Explicit, false, 1});
            ++proposals;
        }
    };
    ui.beginLink(ui.blank);
    const auto mid = ui.preview;
    check(ui.previews == 1, "An owner can offer creation without direct connection");
    ui.mouse(0, false);
    const auto& state = ui.state;
    check(state.drag.mode == NodeGraphDrag::Mode::Idle && state.contextKind == GraphContext::DropLink &&
          state.contextNode == 42 && state.contextPort == 0 && state.contextRevision == 12 &&
          near(state.contextGraphPos, {128, 168}) && near(ui.anchor, ui.blank), "Release opens the drop menu");
    auto other = state;
    other.contextPort = 8;
    check(other != state, "State comparison distinguishes different outputs of one node");
    ui.move({80, 110});
    ui.frame();
    check(ui.previews == 4 && near(ui.preview, mid) && near(ui.anchor, ui.blank) && !proposals,
          "The dashed preview stays anchored while browsing the popup");
    ui.io.AddInputCharactersUTF8("Wai");
    ui.frame();
    ui.key(ImGuiKey_Enter);
    check(proposals == 1 && ui.data.nodes.size() == 3 && ui.data.edges.back().to == 99 &&
          state.contextKind == GraphContext::None && state.contextPort == noGraphId &&
          state.contextNode == noGraphId && near(state.contextGraphPos, {}), "Selection creates, links and closes once");
    const int count = ui.previews;
    ui.frame();
    check(ui.previews == count && proposals == 1, "Closed popup leaves no pending preview or second edit");
}

void linkTargets() {
    LinkFixture ui;
    int created = 0, connected = 0, backgrounds = 0;
    ui.hooks.connect = [&](auto from, auto pin, auto to, auto input) {
        check(from == 42 && pin == 0 && to == 17 && input == 5, "Only the snapped input can connect");
        ++connected;
    };
    ui.hooks.drawBackgroundContext = [&](ImVec2) { ++backgrounds; };
    ui.drop(ui.blank);
    check(!backgrounds && !connected && ui.state.contextKind == GraphContext::None,
          "An unregistered blank drop remains a cancellation");

    ui.hooks.drawDropLinkContext = [&](auto, auto, ImVec2) { ++created; ImGui::MenuItem("Create"); };
    ui.drop({ui.input.x - 18, ui.input.y});
    check(connected == 1 && !created, "Snapping takes priority over creation outside the node");
    ui.hooks.validate = [](auto, auto, auto, auto) { return "Locked"; };
    ui.drop({ui.input.x - 18, ui.input.y});
    ui.hooks.validate = {};
    ui.data.nodes[1].inputs[0].editable = false;
    setLanguage(Language::TraditionalChinese);
    ui.beginLink(ui.input);
    check(ui.state.drag.rejection == "此連接埠為唯讀", "Read-only targets give a localized rejection");
    ui.mouse(0, false);
    setLanguage(Language::English);
    ui.data.nodes[1].inputs[0].editable = true;
    ui.drop(ui.otherOutput);
    ui.drop(ui.node);
    ui.drop(ui.wire);
    ui.drop({9, 20});
    ui.drop(ui.output);
    ui.io.MouseDragThreshold = 60;
    ui.drop({ui.output.x + 30, ui.output.y + 30});
    ui.io.MouseDragThreshold = 6;
    ui.data.nodes[0].outputs[1].editable = false;
    ui.drop(ui.blank);
    ui.data.nodes[0].outputs[1].editable = true;
    check(!backgrounds && !created && connected == 1, "Occupied, locked, outside and short drops never create");

    ui.beginLink(ui.blank);
    ++ui.hooks.revision;
    ui.mouse(0, false);
    ui.beginLink(ui.blank);
    ui.key(ImGuiKey_Escape);
    ui.mouse(0, false);
    ui.beginLink(ui.blank);
    ui.mouse(1, true);
    ui.mouse(1, false);
    ui.mouse(0, false);
    check(!backgrounds && !created && connected == 1, "Changed revision, Escape and right-click cancel a held wire");
}

void dismissLinkMenu() {
    LinkFixture ui;
    std::string filter;
    int calls = 0;
    ui.hooks.drawDropLinkContext = [&](auto, auto, ImVec2) {
        ++calls;
        check(!nodeCreateMenu("types", {{"line", "Line", ""}}, filter), "Dismissal must not choose a type");
    };
    const auto open = [&] {
        ui.drop(ui.blank);
        ui.frame();
        ui.frame();
        check(ui.state.contextKind == GraphContext::DropLink, "Menu can reopen after dismissal");
    };
    const auto closed = [&](const char* message) {
        const int before = calls, count = ui.previews;
        ui.frame();
        check(ui.state.contextKind == GraphContext::None && ui.state.contextNode == noGraphId &&
              ui.state.contextPort == noGraphId && ui.state.contextRevision == 0 &&
              calls == before && ui.previews == count, message);
    };
    open();
    ui.io.AddInputCharactersUTF8("No match");
    ui.frame();
    ui.key(ImGuiKey_Escape);
    closed("One Escape closes a focused search and its preview");
    open();
    ui.click({70, 90}, 0);
    closed("Clicking outside discards the drop");
    open();
    ++ui.hooks.revision;
    closed("Revision invalidates the pending wire before drawing");
    open();
    ui.data.nodes[0].outputs[1].editable = false;
    closed("A locked source cannot be used from an old popup");
    ui.data.nodes[0].outputs[1].editable = true;
    open();
    const auto savedOutput = ui.data.nodes[0].outputs.back();
    ui.data.nodes[0].outputs.pop_back();
    closed("A removed output invalidates the popup without accessing stale ports");
    ui.data.nodes[0].outputs.push_back(savedOutput);
    open();
    ui.clip = NodeGraphRect{{ui.output.x + 3, 0}, {820, 420}};
    closed("A hidden source cannot keep a pending wire alive");
    ui.clip.reset();
    open();
    ui.clip = NodeGraphRect{{0, 0}, {ui.blank.x - 3, 420}};
    closed("A hidden drop anchor dismisses the popup instead of moving the preview to the border");
    ui.clip.reset();
    open();
    ui.io.AddFocusEvent(false);
    closed("Losing application focus cancels pending creation");
    ui.io.AddFocusEvent(true);
    ui.frame();
    open();
    ui.hooks.drawDropLinkContext = {};
    closed("Unregistering the callback clears the popup and its preview");
}

void captureAndClipping() {
    LinkFixture ui;
    int created = 0, connected = 0, removed = 0;
    ui.hooks.connect = [&](auto, auto, auto, auto) { ++connected; };
    ui.hooks.disconnect = [&](auto) { ++removed; };
    ui.hooks.drawDropLinkContext = [&](auto, auto, ImVec2) { ++created; ImGui::MenuItem("Create"); };
    ui.click(ui.wire, 0);
    ImVec2 button{};
    ui.widgets = [&] {
        ImGui::Button("Other control");
        button = ImGui::GetItemRectMin();
        button.x += 8;
        button.y += 6;
    };
    ui.frame();
    ui.click(button, 0);
    ui.key(ImGuiKey_Delete);
    check(!removed, "Delete in a sibling control cannot disconnect a wire");

    ui.clip = NodeGraphRect{{ui.output.x + 3, 0}, {820, 420}};
    ui.move({ui.output.x + 5, ui.output.y});
    ui.mouse(0, true);
    ui.move(ui.blank);
    ui.mouse(0, false);
    check(!created, "An output behind the parent clip cannot initiate a wire");
    ui.clip = NodeGraphRect{{0, 0}, {ui.input.x - 4, 420}};
    ui.drop({ui.input.x + 2, ui.input.y});
    check(!connected && !created, "A clipped release cannot connect or create");
    ui.drawClipOnly = true;
    ui.drop(ui.blank);
    check(!created, "A release outside the parent draw clip is not blank canvas");
    ui.io.AddMouseWheelEvent(0, 1);
    ui.frame();
    check(ui.state.zoom == .5F, "Wheel zoom respects the visible region");
    ui.drawClipOnly = false;
    ui.clip.reset();
    ui.drop(ui.blank);
    check(created == 1, "A visible drop still opens the popup");
    ui.clip = NodeGraphRect{{0, 0}, {1, 1}};
    ui.frame();
    check(ui.state.contextKind == GraphContext::None && created == 1, "Clipping the entire canvas closes its menu");
    ui.clip.reset();
    ui.beginLink(ui.blank);
    ui.disabled = true;
    ui.mouse(0, false);
    ui.disabled = false;
    check(created == 1 && ui.state.drag.mode == NodeGraphDrag::Mode::Idle, "Disabling a canvas cancels capture");

    ui.data.nodes.push_back({99, "Cover"});
    ui.data.nodes.back().position = ImVec2{-292, -70};
    const ImVec2 margin{ui.output.x + 10, ui.output.y};
    ui.move(margin);
    ui.mouse(0, true);
    check(ui.state.drag.mode == NodeGraphDrag::Mode::Link, "An exposed pin remains accessible below a short card");
    ui.mouse(0, false);
    // Move the short card down over the second pin. The same pointer is still outside the card.
    ui.data.nodes.back().position = ImVec2{-292, -14};
    ui.move(margin);
    ui.mouse(0, true);
    check(ui.state.drag.mode != NodeGraphDrag::Mode::Link, "A hidden pin has no protruding hit margin");
    ui.move(ui.blank);
    ui.mouse(0, false);
    check(created == 1, "The invisible hit margin of a covered output cannot start a link");
}

void navigation() {
    Fixture ui;
    ImGui::GetStyle().FontScaleDpi = 1.5F;
    for (const int button : {ImGuiMouseButton_Middle, ImGuiMouseButton_Right}) {
        const auto start = ui.center;
        ui.move(start);
        ui.mouse(button, true);
        ui.move({start.x + 3, start.y});
        ui.move({start.x + 12, start.y + 6});
        ui.io.AddMousePosEvent(start.x + 30, start.y + 15);
        ui.mouse(button, false);
        check(near({ui.state.panX, ui.state.panY}, {20, 10}) && ui.state.contextKind == GraphContext::None,
              "Pan includes motion below threshold and on the release frame at high DPI");
        ui.state.panX = ui.state.panY = 0;
    }
    ui.move({ui.center.x + 90, ui.center.y + 60});
    ui.io.AddMouseWheelEvent(0, 1);
    ui.frame();
    check(ui.state.zoom > 1 && near({ui.state.panX + 60 * ui.state.zoom, ui.state.panY + 40 * ui.state.zoom},
                                     {60, 40}), "Zoom keeps the logical point under the cursor at high DPI");
    for (float dpi : {.75F, 1.F, 1.5F, 2.F, 3.F}) {
        ImGui::GetStyle().FontScaleDpi = dpi;
        ui.state.panX = ui.state.panY = 0;
        ui.state.zoom = 1;
        ui.move({ui.center.x + 60 * dpi, ui.center.y - 32 * dpi});
        for (float steps : {1.F, -1.F, 20.F, -100.F}) {
            ui.io.AddMouseWheelEvent(0, steps);
            ui.frame();
            check(near({ui.state.panX + 60 * ui.state.zoom, ui.state.panY - 32 * ui.state.zoom}, {60, -32}),
                  "Wheel reversal and zoom limits keep the same logical cursor point");
            if (steps == 20) check(ui.state.zoom == NodeGraphCanvas::maxZoom, "Zoom stops at the upper bound");
            if (steps == -100) check(ui.state.zoom == NodeGraphCanvas::minZoom, "Zoom stops at the lower bound");
        }
    }
}

void interactions() {
    Fixture ui;
    auto& state = ui.state;
    int backgrounds = 0, nodes = 0;
    ImVec2 world{};
    std::vector<std::vector<NodeGraphId>> removed;
    ui.hooks.emptyHint = "Right-click to create a node";
    ui.hooks.drawBackgroundContext = [&](ImVec2 p) { ++backgrounds; world = p; ImGui::MenuItem("Create"); };
    ui.hooks.drawNodeContext = [&](NodeGraphId id) {
        check(id == 42, "Node callback receives stable ID");
        ++nodes;
        ImGui::MenuItem("Inspect");
    };
    ui.hooks.removeNodes = [&](const auto& ids) { removed.push_back(ids); };
    ImGui::GetStyle().FontScaleDpi = 1.5F;
    state.zoom = .5F;
    state.panX = 24;
    state.panY = -12;
    const ImVec2 blank{ui.center.x + 60, ui.center.y - 48};
    ui.click(blank);
    check(backgrounds == 1 && state.contextKind == GraphContext::Background &&
          near(world, {32, -40}) && near(ui.observed, blank), "Empty canvas inverts DPI, zoom and pan");
    ui.move({120, 80});
    check(backgrounds == 2 && near(state.contextGraphPos, world) && near(world, {32, -40}),
          "Popup retains its logical anchor");
    ++ui.hooks.revision;
    ui.frame();
    check(backgrounds == 2 && state.contextKind == GraphContext::None, "Revision expires popup");
    ui.move(blank);
    ui.mouse(1, true);
    ui.move({blank.x + 45, blank.y + 30});
    ui.mouse(1, false);
    check(backgrounds == 2 && near({state.panX, state.panY}, {54, 8}), "Drag pans without a menu");
    ui.mouse(1, true);
    ui.move(blank);
    ui.move({blank.x + 45, blank.y + 30});
    ui.mouse(1, false);
    check(backgrounds == 2, "Returning to press point remains a drag");
    ui.move({19, 100});
    ui.mouse(1, true);
    ui.move({16, 100});
    ui.mouse(1, false);
    check(backgrounds == 2, "Outside release cancels click");

    ImGui::GetStyle().FontScaleDpi = 1;
    ui.data.nodes = {{42, "Mix"}, {17, "Output"}};
    ui.frame();
    ui.click({ui.center.x - 370, ui.center.y - 165});
    check(backgrounds == 3, "Populated canvas background");
    ++ui.hooks.revision;
    ui.frame();
    ui.click(ui.node);
    check(nodes == 1 && state.selectedNode == 42 && state.contextNode == 42 &&
          state.contextKind == GraphContext::Node && near(ui.observed, ImVec2{std::floor(ui.node.x), std::floor(ui.node.y)}), "Right click selects node");
    ui.key(ImGuiKey_Delete);
    check(removed.empty(), "Popup blocks deletion");
    ++ui.hooks.revision;
    ui.frame();
    ui.key(ImGuiKey_Delete);
    check(removed == std::vector<std::vector<NodeGraphId>>{{42}}, "Delete submits a single selection once");
    state.selectedNode = 17;
    state.selection = {42, 17};
    ui.click(ui.node);
    check(state.selection.size() == 2 && state.selectedNode == 17, "Context preserves group selection");
    ++ui.hooks.revision;
    ui.frame();
    ui.key(ImGuiKey_Delete);
    check(removed.size() == 2 && removed.back() == state.selection, "Delete submits the group together");

    ImVec2 field{};
    std::string name;
    ui.widgets = [&] {
        inputText("Name", name);
        field = ImGui::GetItemRectMin();
        field.x += 10;
        field.y += 8;
    };
    ui.frame();
    ui.click(field, 0);
    ui.io.AddInputCharactersUTF8("AB");
    ui.frame();
    ui.key(ImGuiKey_Home);
    ui.key(ImGuiKey_Delete);
    check(name == "B" && removed.size() == 2, "Text editing owns Delete");
    ui.widgets = [&] { ImGui::Button("Other"); };
    ui.click(field, 0);
    ui.key(ImGuiKey_Delete);
    check(removed.size() == 2, "Another control in the same window owns focus");
}

void search() {
    Fixture ui;
    std::string filter;
    const std::vector<NodeCreateEntry> entries{{"float", "Number", "Input"}, {"lerp", "Blend", "Math"},
                                               {"texture", "Sample", "Input"}};
    std::optional<std::string> picked;
    ImVec2 result{};
    ui.hooks.drawBackgroundContext = [&](ImVec2) {
        if (auto id = nodeCreateMenu("create", entries, filter)) picked = id;
        const auto end = ImGui::GetItemRectMax();
        result = {end.x - 80, end.y - ImGui::GetTextLineHeight() * .5F};
    };
    ui.click(ui.center);
    ui.frame();
    ui.frame();
    ui.io.AddInputCharactersUTF8("bLe");
    ui.frame();
    ui.frame();
    ui.frame();
    check(filter == "bLe", "Popup focuses the search input automatically");
    ui.click(result, 0);
    check(picked == "lerp", "Case-insensitive filtering returns the stable type ID");
    check(ui.state.contextKind == GraphContext::None, "Choosing a type closes the host");
}

void compactCreateMenu() {
    Fixture ui;
    ui.io.DisplaySize = {512, 396};
    ImGui::GetStyle().FontScaleDpi = 3;
    ui.io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    std::vector<NodeCreateEntry> entries;
    for (int i = 0; i < 24; ++i)
        entries.push_back({std::to_string(i), "Dialogue " + std::to_string(i), "Story"});
    std::optional<std::string> chosen;
    std::string filter;
    ImVec2 popup{}, extent{};
    ui.hooks.drawBackgroundContext = [&](ImVec2) {
        if (auto type = nodeCreateMenu("compact", entries, filter)) chosen = type;
        popup = ImGui::GetWindowPos();
        extent = ImGui::GetWindowSize();
    };
    ui.frame();
    ui.click({466, 350});
    for (int i = 0; i < 5; ++i) ui.frame();
    if (popup.x + extent.x > ui.io.DisplaySize.x || popup.y + extent.y > ui.io.DisplaySize.y)
        std::cerr << "Creation menu at " << popup.x << ", " << popup.y << " size " << extent.x << " x " << extent.y << '\n';
    check(popup.x >= 0 && popup.y >= 0 && popup.x + extent.x <= ui.io.DisplaySize.x &&
          popup.y + extent.y <= ui.io.DisplaySize.y, "High-DPI menus fit near the bottom-right corner");
    ui.io.AddInputCharactersUTF8("dialogue 19");
    ui.frame();
    ui.key(ImGuiKey_KeypadEnter);
    check(chosen == "19" && ui.state.contextKind == GraphContext::None, "Numpad Enter accepts the filtered type");
}

void compactDropLink() {
    LinkFixture ui;
    ui.io.DisplaySize = {800, 520};
    std::vector<NodeCreateEntry> entries;
    for (int i = 0; i < 9; ++i)
        entries.push_back({std::to_string(i), "Choice " + std::to_string(i), "Story"});
    std::string filter;
    ImVec2 menu{}, size{};
    ui.hooks.drawDropLinkContext = [&](auto, auto, ImVec2) {
        nodeCreateMenu("drop", entries, filter);
        menu = ImGui::GetWindowPos();
        size = ImGui::GetWindowSize();
    };
    ui.drop(ui.blank);
    ui.frame();
    ui.frame();
    check(ui.state.contextKind == GraphContext::DropLink && menu.x >= ui.blank.x &&
          menu.x + size.x <= ui.io.DisplaySize.x && menu.y + size.y <= ui.io.DisplaySize.y,
          "A narrow menu fits beside the drop instead of hiding the preview");
    ui.key(ImGuiKey_Escape);

    ui.io.DisplaySize = {1200, 850};
    const ImVec2 reverse{ui.center.x + 100, ui.center.y - 125};
    ui.move(ui.otherOutput);
    ui.mouse(0, true);
    ui.move(reverse);
    ui.mouse(0, false);
    ui.frame();
    ui.frame();
    check(ui.state.contextKind == GraphContext::DropLink && ui.state.contextNode == 17 &&
          menu.x >= 0 && menu.x + size.x <= reverse.x + 1, "A backward drop leaves the source visible to the right");
    ui.key(ImGuiKey_Escape);
}

void quickDrop() {
    LinkFixture ui;
    ui.data.edges.clear();
    ui.hooks.connect = [](auto, auto, auto, auto) { check(false, "A blank drop cannot also connect directly"); };
    ImVec2 choice{};
    int selected = 0;
    ui.hooks.drawDropLinkContext = [&](NodeGraphId from, NodeGraphId pin, ImVec2) {
        check(from == 42 && pin == 0, "Short drags keep the correct source");
        if (ImGui::MenuItem("Create")) ++selected;
        choice = itemCenter();
    };
    ui.move(ui.output);
    ui.mouse(0, true);
    ui.io.AddMousePosEvent(ui.output.x + 21, ui.output.y);
    ui.mouse(0, false);
    ui.frame();
    ui.frame();
    check(ui.state.contextKind == GraphContext::DropLink, "A fast release past the output hit box is a blank drop");
    ui.click(choice, 0);
    check(selected == 1 && ui.state.contextKind == GraphContext::None, "Picking with the mouse closes the drop popup");
}

void controls() {
    Fixture ui;
    setLanguage(Language::English);
    int selected = 0;
    AssetBindingBarSpec asset{"Example.graph", "Player", true, [&] { ++selected; }};
    EmptyStateCardSpec card{"Graph", "Assign this asset to a component.", "Create", "Open"};
    AssetBindingAction binding = AssetBindingAction::None;
    EmptyStateAction choice = EmptyStateAction::None;
    ImVec2 object{}, ping{}, save{}, primary{}, secondary{};
    ui.widgets = [&] {
        const auto origin = ImGui::GetCursorScreenPos();
        const auto area = ImGui::GetContentRegionAvail();
        const auto& style = ImGui::GetStyle();
        const auto action = assetBindingBar(asset);
        if (action != AssetBindingAction::None) binding = action;
        const float y = origin.y + 13;
        const float end = origin.x + area.x;
        object = {origin.x + area.x * .65F, y};
        ping = {end - buttonWidth("Save") - style.ItemSpacing.x - buttonWidth("Ping") * .5F, y};
        save = {end - buttonWidth("Save") * .5F, y};
        check(std::abs(ImGui::GetItemRectMax().x - end) < 1 &&
              std::abs(ImGui::GetItemRectSize().x - buttonWidth("Save")) < 1 &&
              std::abs((ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * .5F - y) <= .5F,
              "Binding exposes Save as the last centered hit target");
        check(std::abs(ImGui::GetCursorScreenPos().y - origin.y - 26 - style.ItemSpacing.y) < 1,
              "Binding stays on one 26 px row");

        const auto top = ImGui::GetCursorScreenPos();
        const auto avail = ImGui::GetContentRegionAvail();
        const auto mid = ImVec2{top.x + avail.x * .5F, top.y + avail.y * .5F};
        primary = {mid.x - (buttonWidth("Open") + style.ItemSpacing.x) * .5F,
                   mid.y + ImGui::GetTextLineHeightWithSpacing()};
        secondary = {mid.x + (buttonWidth("Create") + style.ItemSpacing.x) * .5F, primary.y};
        const auto result = emptyStateCard(card);
        if (result != EmptyStateAction::None) choice = result;
    };
    ui.frame();
    ui.frame();
    ui.click(object, 0);
    check(binding == AssetBindingAction::SelectObject && selected == 1, "Select bound object once");
    asset.boundTo.clear();
    binding = AssetBindingAction::None;
    ui.click(object, 0);
    check(binding == AssetBindingAction::None && selected == 1, "Unbound has no select action");
    ui.click(ping, 0);
    check(binding == AssetBindingAction::Ping, "Ping action");
    ui.click(save, 0);
    check(binding == AssetBindingAction::Save, "Save action");
    card.primaryDisabled = true;
    card.primaryTooltip = "Read only";
    ui.click(primary, 0);
    check(choice == EmptyStateAction::None, "Disabled primary is inert");
    card.primaryDisabled = false;
    ui.click(primary, 0);
    check(choice == EmptyStateAction::Primary, "Primary action");
    ui.click(secondary, 0);
    check(choice == EmptyStateAction::Secondary, "Secondary action");
}

void narrowCard() {
    Fixture ui;
    ImVec2 lowerLine{};
    int opened = 0;
    ui.widgets = [&] {
        if (ImGui::BeginChild("small-panel", {172, 300})) {
            const auto start = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
            // The lower line of the wrapped button must be both visible and clickable.
            lowerLine = {start.x + room.x * .5F, start.y + room.y * .5F + 29};
            if (emptyStateCard({"Story", "", "Open an existing story graph from this project", ""}) ==
                EmptyStateAction::Primary) ++opened;
        }
        ImGui::EndChild();
    };
    ui.frame();
    ui.frame();
    ui.click(lowerLine, 0);
    check(opened == 1, "A long empty-state action keeps all its lines inside the button");
}

void palette() {
    const auto t = ThemeTokens::dark();
    const auto checkColor = [](ImVec4 color, int r, int g, int b, const char* role) {
        check(ImGui::ColorConvertFloat4ToU32(color) == IM_COL32(r, g, b, 255), role);
    };
    checkColor(t.recessed, 24, 26, 30, "Recessed");
    checkColor(t.surface, 36, 38, 43, "Surface");
    checkColor(t.control, 47, 50, 57, "Control");
    checkColor(t.hover, 58, 62, 71, "Hover");
    checkColor(t.border, 20, 22, 25, "Border");
    checkColor(t.divider, 56, 60, 69, "Divider");
    checkColor(t.toolbar, 29, 31, 36, "Toolbar");
    checkColor(t.toolbarEdge, 18, 20, 24, "Toolbar divider");
    checkColor(t.accent, 43, 108, 176, "Accent");
    checkColor(t.accentHover, 54, 124, 198, "Accent hover");
    checkColor(t.primaryText, 255, 255, 255, "Primary text");
    checkColor(t.selected, 39, 67, 97, "Selection");
    checkColor(t.selectedHover, 47, 81, 117, "Selection hover");
    checkColor(t.text, 228, 231, 236, "Text");
    checkColor(t.muted, 150, 157, 168, "Muted");
}

bool hasColor(int first, ImVec4 color) {
    const auto& v = ImGui::GetWindowDrawList()->VtxBuffer;
    return std::any_of(v.begin() + first, v.end(), [&](const auto& vertex) {
        return vertex.col == ImGui::GetColorU32(color);
    });
}

void breadcrumbs() {
    Fixture ui;
    const auto t = ThemeTokens::dark();
    ImGui::GetStyle().FrameBorderSize = 2;
    std::vector<std::size_t> clicks;
    ImVec2 root{}, middle{}, leaf{}, collapsed{}, tail{};
    bool hovering = false, disabled = false, clear = false;
    ui.widgets = [&] {
        const auto start = ImGui::GetCursorScreenPos();
        check(!breadcrumbBar("empty", {}) && near(start, ImGui::GetCursorScreenPos()), "Empty path takes no space");
        const auto first = ImGui::GetWindowDrawList()->VtxBuffer.Size;
        if (auto index = breadcrumbBar("path", {"Folder", "Folder", "Folder"})) clicks.push_back(*index);
        const auto end = ImGui::GetItemRectMax();
        check(near(ImGui::GetItemRectMin(), start) && end.y == start.y + ImGui::GetFrameHeight(),
              "Path fits a single toolbar row");
        check(hasColor(first, t.muted) && hasColor(first, t.selectedText) && !hasColor(first, t.control),
              "Muted separators and highlighted leaf have no solid button plates");
        hovering = hasColor(first, t.hover);
        middle = itemCenter();
        root = {start.x + 10, middle.y};
        leaf = {end.x - 10, middle.y};
        if (clear) {
            check(!breadcrumbBar("narrow", {}), "Cleared paths have no selection");
            return;
        }
        ImGui::BeginDisabled(disabled);
        const auto picked = breadcrumbBar("narrow", {"Assets", "Long##Folder", "Another folder", "Leaf"}, 112);
        ImGui::EndDisabled();
        if (picked) clicks.push_back(*picked);
        check(ImGui::GetItemRectSize().x <= 112 && ImGui::GetItemRectSize().y == ImGui::GetFrameHeight(),
              "Deep paths fit the requested width");
        collapsed = {ImGui::GetItemRectMin().x + 8, itemCenter().y};
        tail = {ImGui::GetItemRectMax().x - 8, itemCenter().y};
    };
    ui.frame();
    check(!hovering, "Navigation has a transparent idle state");
    ui.move(root);
    check(hovering, "Only hover adds a soft fill");
    ui.click(root, 0);
    ui.click(middle, 0);
    ui.click(leaf, 0);
    ui.click(tail, 0);
    check(clicks == std::vector<std::size_t>{0, 1, 2, 3}, "Repeated and abbreviated paths keep original indices");
    ui.click(collapsed, 0);
    ui.frame();
    check(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel),
          "Collapsed ancestors are reachable");
    ui.key(ImGuiKey_Escape);
    check(!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel) &&
          clicks.size() == 4, "Escape dismisses the ancestor list without navigation");
    for (bool remove : {false, true}) {
        disabled = false;
        ui.click(collapsed, 0);
        ui.frame();
        check(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel),
              "An ancestor list can reopen after cancellation");
        clear = remove;
        disabled = !remove;
        ui.frame();
        check(!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel),
              "Disabled or empty paths dismiss the ancestor popup");
    }
}

void conflicts() {
    Fixture ui;
    const auto t = ThemeTokens::dark();
    std::vector<ConflictAction> actions;
    ImVec2 reload{}, overwrite{}, dismiss{}, stacked{};
    bool disabled = false;
    ui.widgets = [&] {
        const auto first = ImGui::GetWindowDrawList()->VtxBuffer.Size;
        const auto origin = ImGui::GetCursorScreenPos();
        const auto width = ImGui::GetContentRegionAvail().x;
        const auto before = ImGui::GetID("next");
        ImGui::BeginDisabled(disabled);
        auto result = conflictBanner("story", "Intro.story changed on disk.");
        ImGui::EndDisabled();
        if (result != ConflictAction::None) actions.push_back(result);
        const auto size = ImGui::GetItemRectSize();
        check(near(ImGui::GetItemRectMin(), origin) && std::abs(width - size.x) < 1 &&
              size.y < ImGui::GetFrameHeight() * 2 && ImGui::GetID("next") == before,
              "Wide banner reserves one row and restores the ID stack");
        if (!disabled && !ImGui::IsItemHovered())
            check(hasColor(first, t.warning) && hasColor(first, t.accent) && hasColor(first, t.primaryText) &&
                  !hasColor(first, t.danger), "Banner uses an amber edge and one primary action");
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        float right = origin.x + width - 8;
        const auto buttonCenter = [&](const char* label) {
            const float w = buttonWidth(label);
            const ImVec2 center{right - w * .5F, origin.y + size.y * .5F};
            right -= w + gap;
            return center;
        };
        dismiss = buttonCenter("Dismiss");
        overwrite = buttonCenter("Overwrite Disk");
        reload = buttonCenter("Reload from Disk");

        if (ImGui::BeginChild("narrow", {174, 240})) {
            const auto room = ImGui::GetContentRegionAvail().x;
            result = conflictBanner("mixer", "Master.mix was edited externally. Unsaved changes will be lost on reload.");
            if (result != ConflictAction::None) actions.push_back(result);
            check(ImGui::GetItemRectSize().x <= room && ImGui::GetItemRectSize().y > 4 * ImGui::GetFrameHeight(),
                  "A narrow conflict wraps its message and stacks all actions");
            stacked = {itemCenter().x, ImGui::GetItemRectMax().y - ImGui::GetFrameHeight() * .5F - 6};
        }
        ImGui::EndChild();
    };
    ui.frame();
    ui.frame();
    ui.click(reload, 0);
    ui.click(overwrite, 0);
    ui.click(dismiss, 0);
    disabled = true;
    ui.click(overwrite, 0);
    ui.click(stacked, 0);
    check(actions == std::vector<ConflictAction>{ConflictAction::ReloadFromDisk, ConflictAction::OverwriteDisk,
          ConflictAction::Dismiss, ConflictAction::Dismiss}, "Banner actions are isolated, explicit and fire once");
}

void compactConflict() {
    Fixture ui;
    ImGui::GetStyle().FontScaleDpi = 3;
    std::vector<ConflictAction> actions;
    ImVec2 first{}, second{}, third{};
    ui.widgets = [&] {
        if (ImGui::BeginChild("banner", {232, 356})) {
            const auto start = ImGui::GetCursorScreenPos();
            const auto room = ImGui::GetContentRegionAvail();
            const auto result = conflictBanner("small", "Changed");
            if (result != ConflictAction::None) actions.push_back(result);
            const auto end = ImGui::GetItemRectMax();
            const float button = ImGui::GetFrameHeight(), gap = ImGui::GetStyle().ItemSpacing.y;
            check(end.x <= start.x + room.x && end.y <= start.y + room.y &&
                  end.y - start.y > 5 * button, "Three high-DPI actions wrap inside a narrow banner");
            first = {itemCenter().x, start.y + 18 + ImGui::GetTextLineHeight() + gap + button * .5F};
            third = {first.x, end.y - 18 - button * .5F};
            second = {first.x, third.y - button - gap};
        }
        ImGui::EndChild();
    };
    ui.frame();
    ui.frame();
    ui.click(first, 0);
    ui.click(second, 0);
    ui.click(third, 0);
    check(actions == std::vector<ConflictAction>{ConflictAction::ReloadFromDisk, ConflictAction::OverwriteDisk,
          ConflictAction::Dismiss}, "Wrapped actions keep their full hit targets at 300% DPI");
}

void buttons() {
    Fixture ui;
    const auto t = ThemeTokens::dark();
    ImGui::GetStyle().FrameBorderSize = 1;
    ImVec2 ghost{}, primary{}, danger{};
    int clicks = 0;
    ui.widgets = [&] {
        const auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
        const int start = vertices.Size;
        if (button("##ghost", {ButtonVariant::Toolbar, false, false, {}, {60, 22}})) ++clicks;
        ghost = itemCenter();
        if (ImGui::IsItemHovered())
            check(hasColor(start, ImGui::IsItemActive() ? t.selected : t.hover), "Ghost hover and press");
        else check(vertices.Size == start, "Idle ghost has neither fill nor outline");
        const auto filled = [&](ButtonVariant variant, ImVec4 rest, ImVec4 hover, const char* label) {
            const int first = vertices.Size;
            if (button(label, {variant})) ++clicks;
            check(hasColor(first, ImGui::IsItemHovered() ? hover : rest) && hasColor(first, t.primaryText),
                  "Action uses its semantic fill and white label");
            return itemCenter();
        };
        primary = filled(ButtonVariant::Primary, t.accent, t.accentHover, "Create");
        danger = filled(ButtonVariant::Danger, t.danger, t.dangerHover, "Delete");
    };
    ui.frame();
    ui.move(primary);
    ui.move(danger);
    ui.click(ghost, 0);
    check(clicks == 1, "Ghost click only fires on release");
}

void stripsAndSegments() {
    Fixture ui;
    const auto t = ThemeTokens::dark();
    const std::vector<const char*> labels{"Mode", "Mode", "Mode"};
    ImVec2 second{}, last{};
    int current = 0, changes = 0;
    bool disabled = false;
    ui.widgets = [&] {
        const auto originalId = ImGui::GetID("control");
        const auto spacing = ImGui::GetStyle().ItemSpacing;
        const auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
        const auto start = ImGui::GetCursorScreenPos();
        int first = vertices.Size;
        const bool visible = beginToolbarStrip("tools");
        check(visible && hasColor(first, t.toolbar) && hasColor(first, t.divider), "Strip and divider are painted");
        check(!segmentedControl("empty", {}, current), "Empty segments leave selection alone");
        const float w = std::max(ImGui::GetFrameHeight(), buttonWidth("Mode"));
        first = vertices.Size;
        ImGui::BeginDisabled(disabled);
        if (segmentedControl("control", labels, current)) ++changes;
        ImGui::EndDisabled();
        check(near(ImGui::GetItemRectSize(), {3 * w, ImGui::GetFrameHeight()}), "Adjacent segments have no gap");
        if (!disabled) {
            check(hasColor(first, t.control) && hasColor(first, t.muted), "Resting segments use muted text");
            check((hasColor(first, t.accent) || hasColor(first, t.accentHover)) && hasColor(first, t.primaryText),
                  "Exactly one selected index can render a bright label");
        }
        second = itemCenter();
        last = {second.x + w, second.y};
        toolbarSeparator();
        if (button("Reset", {ButtonVariant::Toolbar})) current = 0;
        check(std::abs(itemCenter().y - start.y - 14) <= .5F && ImGui::GetItemRectMin().x > start.x + 3 * w,
              "Separator keeps tools on the centered row");
        endToolbarStrip();
        check(ImGui::GetItemRectSize().y == 28 && near(ImGui::GetStyle().ItemSpacing, spacing) &&
              ImGui::GetID("control") == originalId, "Strip reserves height and restores ID and layout");
        if (beginToolbarStrip("another", 32)) ImGui::TextUnformatted("Other");
        endToolbarStrip();
        check(ImGui::GetItemRectSize().y == 32, "Explicit strip height");
    };
    ui.frame();
    ui.click(second, 0);
    ui.click(second, 0);
    check(current == 1 && changes == 1, "Duplicate labels retain separate indices and reselect is inert");
    disabled = true;
    ui.click(last, 0);
    check(current == 1 && changes == 1, "Disabled segments are inert");
    disabled = false;
    ui.click(last, 0);
    check(current == 2 && changes == 2, "Last segment can be selected");
}

void stripLayout() {
    Fixture ui;
    ImGui::GetStyle().FontScaleDpi = 1.5F;
    ImGui::GetStyle().FrameRounding = 3;
    ui.widgets = [&] {
        if (ImGui::BeginChild("tools", {500, 160}, ImGuiChildFlags_AlwaysUseWindowPadding)) {
            const auto y = ImGui::GetWindowPos().y;
            check(beginToolbarStrip("scaled"), "Top strip is visible");
            const auto& vertices = ImGui::GetWindowDrawList()->VtxBuffer;
            const int begin = vertices.Size;
            segmentButton("##left", 0, 3, false, {50, ImGui::GetFrameHeight()});
            const int first = vertices.Size;
            const auto left = itemCenter();
            ImGui::SameLine(0, 0);
            segmentButton("##middle", 1, 3, true, {50, ImGui::GetFrameHeight()});
            const int second = vertices.Size;
            ImGui::SameLine(0, 0);
            segmentButton("##right", 2, 3, false, {50, ImGui::GetFrameHeight()});
            check(first - begin > 4 && second - first == 4 && vertices.Size - second == first - begin,
                  "Only the two end segments have rounded geometry");
            check(near(itemCenter(), {left.x + 100, left.y}) && std::abs(left.y - y - 21) < 1,
                  "Scaled tools remain centered with no seams");
            endToolbarStrip();
            check(ImGui::GetItemRectMin().y == y && ImGui::GetItemRectSize().y == 42,
                  "Dock padding does not move the top strip down");
            ImGui::PushClipRect({0,0}, {1,1}, true);
            const bool visible = beginToolbarStrip("off-screen");
            endToolbarStrip();
            ImGui::PopClipRect();
            check(!visible && ImGui::GetItemRectSize().y == 42, "Clipped strips reserve space and balance scopes");
            ImGui::Button("After strip");
            check(ImGui::IsItemVisible(), "The parent clip rect is restored");
        }
        ImGui::EndChild();
    };
    ui.frame();
    ui.frame();
}

void overflow() {
    Fixture ui;
    int first = 0, second = 0, actions = 0;
    bool disabled = false;
    ImVec2 more{}, item{};
    ui.widgets = [&] {
        if (beginToolbarStrip("row")) {
            toolbarOverflowMenu("first", [&] { ++first; });
            ImGui::SameLine();
            ImGui::BeginDisabled(disabled);
            toolbarOverflowMenu("second", [&] {
                ++second;
                if (ImGui::MenuItem("Action")) ++actions;
                item = itemCenter();
            });
            ImGui::EndDisabled();
            more = itemCenter();
        }
        endToolbarStrip();
    };
    ui.frame();
    check(!first && !second, "Overflow contents are lazy");
    ui.click(more, 0);
    ui.frame();
    ui.frame();
    check(!first && second > 0, "Only the clicked overflow menu opens");
    ui.click(item, 0);
    const int calls = second;
    ui.frame();
    check(actions == 1 && second == calls, "Action executes once and closes the popup");
    ui.click(more, 0);
    ui.frame();
    const auto opened = second;
    disabled = true;
    ui.frame();
    check(opened > calls && opened == second &&
          !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel),
          "Disabling an open toolbar menu dismisses it without executing the callback");
}

void run(void (*test)()) {
    ImGui::CreateContext();
    test();
    ImGui::DestroyContext();
}
}

int main() {
    try {
        run(interactions);
        run(createFromOutput);
        run(linkTargets);
        run(quickDrop);
        run(compactDropLink);
        run(dismissLinkMenu);
        run(captureAndClipping);
        run(navigation);
        run(search);
        run(compactCreateMenu);
        run(controls);
        run(narrowCard);
        run(palette);
        run(breadcrumbs);
        run(conflicts);
        run(compactConflict);
        run(buttons);
        run(stripsAndSegments);
        run(stripLayout);
        run(overflow);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
