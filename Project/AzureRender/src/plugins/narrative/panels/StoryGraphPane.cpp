#include "StoryGraphPane.hpp"
#include "StoryGraphView.hpp"
#include "StoryNodeEdit.hpp"
#include "plugins/narrative/authoring/StoryCommandEdits.hpp"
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
                   ui::NodeGraphCanvasState& state, std::string& search, std::string& pinned, const SelectLine& select) {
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
            state.focus=pinned.empty() ? ui::GraphFocus::Selected : ui::GraphFocus::FitAll;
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
    if (nodes.size()>GraphView::pageSize) {
        if (view.find(pinned)==ui::noGraphId) pinned.clear();
        const auto label=pinned.empty() ? std::string("固定当前节点") : "取消固定  "+pinned;
        ui::nextToolbarItem(ui::buttonWidth(label.c_str()));
        if (ui::button(label.c_str())) {
            pinned=pinned.empty() ? edit.id : "";
            state.focus=ui::GraphFocus::FitAll;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("切换章节时保留源节点，拖线即可跨页连接");
        edit.ui.observe("story.graph.pin");
    }
    const auto& graph=view.page(document,view.find(edit.id),view.find(pinned));
    const auto& report=view.report();
    if (!report.is_null()) {
        ui::nextToolbarItem(148*edit.ui.dpi);
        ImGui::TextDisabled("%zu errors   %zu warnings",report.at("errors").get<std::size_t>(),report.at("warnings").get<std::size_t>());
    }
    ui::NodeGraphEditHooks graphHooks;
    graphHooks.revision=edit.revision;
    std::string operation;
    Json request;
    graphHooks.validate=[&](auto from,auto output,auto to,auto input) {
        const auto args=view.connect(nodes,from,output,to,input);
        return args.empty() ? std::string("端口已变化") : routeProblem(document,args,*view.catalog());
    };
    graphHooks.connect = [&](auto from,auto output,auto to,auto input) {
        request=view.connect(nodes,from,output,to,input);
        operation="story.graph.route";
    };
    graphHooks.disconnectMany=[&](const auto& ids) {
        auto edges=Json::array();
        for (auto id : ids) {
            const auto& edge=graph.edges.at(id-1);
            auto args=view.connect(nodes,edge.from,edge.resource,edge.to,edge.input);
            if (args.empty()) return;
            args.erase("next");
            args.erase("input");
            args.erase("link");
            edges.push_back(std::move(args));
        }
        operation="story.graph.disconnect";
        request={{"edges",std::move(edges)}};
    };
    graphHooks.disconnectPort=[&](auto node,auto pin,bool output) {
        auto edges=view.incident(document,node,pin,output);
        if (edges.empty()) return;
        operation="story.graph.disconnect";
        request={{"edges",std::move(edges)}};
    };
    graphHooks.arrange=[&](const ui::NodeGraphPlacements& placements) {
        operation="story.graph.arrange";
        for (const auto& [id,point] : placements)
            request["positions"].push_back({{"node",nodes.at(id-1).at("id")},{"x",point.x},{"y",point.y}});
    };
    // Keep projected anchors within the host observation budget at overview
    // zoom. Gesture feedback is always available, even in a 512-choice book.
    std::size_t visibleWires=0,visiblePorts=0;
    if (edit.ui.observeRect) graphHooks.observe=[&](ui::GraphPart part,auto id,auto port,ImVec2 p) {
        if (part==ui::GraphPart::Wire && visibleWires++>=128) return;
        if ((part==ui::GraphPart::Input || part==ui::GraphPart::Output) && visiblePorts++>=256) return;
        auto key=std::string("story.graph.")+ui::graphPartName(part);
        if (part<=ui::GraphPart::Wire) key+="."+std::to_string(id);
        if (part==ui::GraphPart::Input || part==ui::GraphPart::Output) key+="."+std::to_string(port);
        edit.ui.observeRect(key,{p.x-3,p.y-3,6,6});
    };
    const auto graphArea=ImGui::GetContentRegionAvail();
    story::frameTallNode(graph,state,graphArea.y/edit.ui.dpi);
    state = ui::NodeGraphCanvas::draw("story.graph.canvas", graph, state, graphArea, graphHooks);
    if (!operation.empty() && !request.empty()) {
        request["generation"]=graphHooks.revision;
        if (edit.apply(operation,std::move(request)) && operation!="story.graph.arrange")
            state.selectedEdge=ui::noGraphId;
    } else if (state.drag.mode==ui::NodeGraphDrag::Mode::Idle && state.selectedNode!=ui::noGraphId &&
               state.selectedNode!=view.find(edit.id) && state.selectedNode<=nodes.size()) {
        const auto focus=state.focus;
        select(nodes.at(state.selectedNode - 1).at("id"));
        state.focus=focus;
    }
    edit.ui.observe("story.graph");
}
} // namespace azurerender::story
