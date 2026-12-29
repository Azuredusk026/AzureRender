#include "StoryGraphPane.hpp"
#include "StoryGraphView.hpp"
#include "StoryNodeEdit.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>

namespace azurerender::story {
using Json = nlohmann::json;

void drawOutline(const NodeEdit& edit, const Json& document, const Json& line,
                 bool layered, const SelectLine& select) {
    const auto& nodes = document.at("nodes");
    ImGui::SeparatorText("Chapters");
    for (const auto& chapter : document.at("chapters")) {
        const auto chapterId = chapter.at("id").get<std::string>();
        const auto chapterTitle = chapter.value("title", chapterId);
        if (!ImGui::TreeNodeEx(chapterId.c_str(), ImGuiTreeNodeFlags_DefaultOpen, "%s", chapterTitle.c_str())) continue;
        for (const auto& fragment : chapter.at("scenes")) {
            const auto fragmentTitle = fragment.value("title", fragment.at("id").get<std::string>());
            ImGui::TextDisabled("%s", fragmentTitle.c_str());
            const auto& names=fragment.at("nodes");
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(names.size()));
            while (clipper.Step()) for (int i=clipper.DisplayStart; i<clipper.DisplayEnd; ++i) {
                const auto& id=names.at(i).get_ref<const std::string&>();
                if (ImGui::Selectable(id.c_str(),id==edit.id)) select(id);
            }
        }
        ImGui::TreePop();
    }
    ImGui::Separator();
    if (ui::button("New node", {ui::ButtonVariant::Default})) {
        std::string id = "node-" + std::to_string(nodes.size() + 1);
        while (std::any_of(nodes.begin(), nodes.end(), [&](const auto& item) { return item.at("id") == id; })) id += "-x";
        Json request = {{"id", id}, {"after", edit.id}, {"text", "New line"}, {"duration", 1.0}};
        if (layered) request["preset"] = line.value("preset",document.at("presets").empty() ?
                                                       std::string{} : document.at("presets").begin().key());
        if (line.contains("speakerActor")) request["speakerActor"] = line.at("speakerActor");
        else request["speaker"] = line.value("speaker", std::string("Narrator"));
        edit.apply("story.node.insert", std::move(request));
    }
    ImGui::SameLine();
    if (ui::button("Delete node", {ui::ButtonVariant::Default})) edit.apply("story.node.delete", {{"node", edit.id}});
    ui::nextToolbarItem(ui::buttonWidth("Move to end"));
    if (ui::button("Move to end", {ui::ButtonVariant::Default})) edit.apply("story.node.reorder", {{"node", edit.id}});
    edit.ui.observe("story.node.crud");
}

void drawGraphPane(const NodeEdit& edit, const Json& document, GraphView& view,
                   ui::NodeGraphCanvasState& state, std::string& search, const SelectLine& select) {
    const auto& nodes = document.at("nodes");
    ImGui::SetNextItemWidth(std::min(220*edit.ui.dpi,ImGui::GetContentRegionAvail().x*.5F));
    if (ui::inputText("Search nodes", search)) {
        state.search = search;
        const auto found = view.matches(document,search);
        if (!found.empty()) {
            auto id = view.find(search);
            if (id==ui::noGraphId) id=found.front();
            if (nodes.at(id-1).at("id")!=edit.id) select(nodes.at(id-1).at("id"));
            state.selectedNode=id;
            state.focus=ui::GraphFocus::Selected;
        }
    }
    edit.ui.observe("story.graph.search");
    ui::nextToolbarItem(ui::buttonWidth("Fit graph"));
    if (ui::button("Fit graph")) state.focus=ui::GraphFocus::FitAll;
    edit.ui.observe("story.graph.fit");
    ui::nextToolbarItem(ui::buttonWidth("Focus line"));
    if (ui::button("Focus line")) {
        state.selectedNode=view.find(edit.id);
        state.focus=ui::GraphFocus::Selected;
    }
    edit.ui.observe("story.graph.focus");
    const auto& graph=view.page(document,view.find(edit.id));
    const auto& report=view.report();
    if (!report.is_null()) {
        ui::nextToolbarItem(148*edit.ui.dpi);
        ImGui::TextDisabled("%zu errors   %zu warnings",report.at("errors").get<std::size_t>(),report.at("warnings").get<std::size_t>());
    }
    const auto beforeGraph = state.selectedNode;
    ui::NodeGraphEditHooks graphHooks;
    graphHooks.connect = [&](auto from,auto output,auto to,auto input) {
        auto request=view.connect(nodes,from,output,to,input);
        if (!request.empty()) edit.apply("story.graph.route",std::move(request));
    };
    const auto graphArea=ImGui::GetContentRegionAvail();
    story::frameTallNode(graph,state,graphArea.y/edit.ui.dpi);
    state = ui::NodeGraphCanvas::draw("story.graph.canvas", graph, state, graphArea, graphHooks);
    if (state.selectedNode != ui::noGraphId && state.selectedNode != beforeGraph &&
        state.selectedNode <= nodes.size()) {
        select(nodes.at(state.selectedNode - 1).at("id"));
    }
    edit.ui.observe("story.graph");
}
} // namespace azurerender::story
