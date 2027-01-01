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

struct Fixture {
    ImGuiIO& io = ImGui::GetIO();
    NodeGraphViewData data;
    NodeGraphCanvasState state;
    NodeGraphEditHooks hooks;
    ImVec2 center{}, node{}, observed{};
    std::function<void()> widgets;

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
        state = NodeGraphCanvas::draw("graph", data, state, {800, 400}, hooks);
        if (widgets) widgets();
        ImGui::End();
        ImGui::Render();
        check(ImGui::GetDrawData()->TotalVtxCount > 100, "Grid and controls produce geometry");
    }

    void move(ImVec2 p) { io.AddMousePosEvent(p.x, p.y); frame(); }
    void mouse(int button, bool down) { io.AddMouseButtonEvent(button, down); frame(); }
    void click(ImVec2 p, int button = 1) { move(p); mouse(button, true); mouse(button, false); }
    void key(ImGuiKey k) { io.AddKeyEvent(k, true); frame(); io.AddKeyEvent(k, false); frame(); }
};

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

ImVec2 itemCenter() {
    const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    return {(a.x + b.x) * .5F, (a.y + b.y) * .5F};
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
    ImVec2 more{}, item{};
    ui.widgets = [&] {
        if (beginToolbarStrip("row")) {
            toolbarOverflowMenu("first", [&] { ++first; });
            ImGui::SameLine();
            toolbarOverflowMenu("second", [&] {
                ++second;
                if (ImGui::MenuItem("Action")) ++actions;
                item = itemCenter();
            });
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
        run(search);
        run(controls);
        run(palette);
        run(buttons);
        run(stripsAndSegments);
        run(stripLayout);
        run(overflow);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
