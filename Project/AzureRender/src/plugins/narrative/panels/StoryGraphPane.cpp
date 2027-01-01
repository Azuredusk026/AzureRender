#include "StoryGraphPane.hpp"
#include "StoryGraphView.hpp"
#include "StoryNodeEdit.hpp"
#include "StoryLabels.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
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
    ImGui::SeparatorText(label("Chapters","章節"));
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
    if (ui::button(label("New Node","新增節點"), {ui::ButtonVariant::Default})) {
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
    if (ui::button(label("Delete Node","刪除節點"), {ui::ButtonVariant::Default,false,nodes.size()==1}))
        edit.apply("story.graph.remove",{{"generation",edit.revision},{"nodes",{edit.id}}});
    ui::nextToolbarItem(ui::buttonWidth(label("Move to End","移到末端")));
    if (ui::button(label("Move to End","移到末端"), {ui::ButtonVariant::Default})) edit.apply("story.node.reorder", {{"node", edit.id}});
    edit.ui.observe("story.node.crud");
}

void drawGraphPane(const NodeEdit& edit, const Json& document, GraphView& view,
                   ui::NodeGraphCanvasState& state, std::string& search, std::string& pinned, const SelectLine& select) {
    const auto& nodes = document.at("nodes");
    ImGui::SetNextItemWidth(std::min(220*edit.ui.dpi,ImGui::GetContentRegionAvail().x*.5F));
    if (ui::inputText(label("Search Nodes","搜尋節點"), search)) {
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
    ui::nextToolbarItem(ui::buttonWidth(label("Frame All","顯示全部")));
    if (ui::button(label("Frame All","顯示全部"))) state.focus=ui::GraphFocus::FitAll;
    edit.ui.observe("story.graph.fit");
    ui::nextToolbarItem(ui::buttonWidth(label("Focus Node","聚焦節點")));
    if (ui::button(label("Focus Node","聚焦節點"))) {
        state.selectedNode=view.find(edit.id);
        state.focus=ui::GraphFocus::Selected;
    }
    edit.ui.observe("story.graph.focus");
    if (nodes.size()>GraphView::pageSize) {
        if (view.find(pinned)==ui::noGraphId) pinned.clear();
        const auto title=pinned.empty() ? std::string(label("Pin Node","固定節點")) : label("Unpin  ","取消固定  ")+pinned;
        ui::nextToolbarItem(ui::buttonWidth(title.c_str()));
        if (ui::button(title.c_str())) {
            pinned=pinned.empty() ? edit.id : "";
            state.focus=ui::GraphFocus::FitAll;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",label("Keep the source node visible across pages.","跨頁連線時保持來源節點可見。"));
        edit.ui.observe("story.graph.pin");
    }
    ui::NodeGraphEditHooks graphHooks;
    graphHooks.revision=edit.revision;
    graphHooks.emptyHint=label("Right-click the canvas to create a node.","在畫布空白處按右鍵即可建立節點。");
    // A new story already has its entry, so an empty-canvas hint alone
    // would not help its author discover the first right-click.
    if (view.standalone() && nodes.size()==1) {
        const auto hintWidth=ImGui::CalcTextSize(graphHooks.emptyHint.c_str()).x;
        const auto remaining=ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x-ImGui::GetItemRectMax().x;
        if (hintWidth+2*ImGui::GetStyle().ItemSpacing.x<remaining) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s",graphHooks.emptyHint.c_str());
            edit.ui.observe("story.graph.hint");
        }
    }
    const auto& graph=view.page(document,view.find(edit.id),view.find(pinned));
    const auto& report=view.report();
    if (!report.is_null()) {
        ui::nextToolbarItem(148*edit.ui.dpi);
        ImGui::TextDisabled(label("%zu errors   %zu warnings","%zu 個錯誤   %zu 個警告"),report.at("errors").get<std::size_t>(),report.at("warnings").get<std::size_t>());
    }
    std::string operation;
    Json request;
    graphHooks.drawBackgroundContext=[&](ImVec2 graphPos) {
        if (ImGui::IsWindowAppearing()) view.createFilter.clear();
        std::vector<ui::NodeCreateEntry> types{
            {"dialogue",label("Dialogue Line","對話"),{}},
            {"choice",label("Choice / Branch","選項 / 分支"),{}}
        };
        const auto& entries = view.catalog()->entries();
        for (const auto& [id,schema] : entries) {
            std::string title=label("Command / Action","指令 / 動作");
            if (!view.standalone()) title+=" · "+schema.title;
            types.push_back({"command."+id,std::move(title),{}});
        }
        if (const auto kind=ui::nodeCreateMenu("story-create",types,view.createFilter)) {
            operation="story.graph.create";
            request={{"kind",*kind},{"node",edit.id},{"x",graphPos.x},{"y",graphPos.y}};
            if (kind->rfind("command.",0)==0) {
                request["kind"]="command";
                request["type"]=kind->substr(8);
            }
        }
        edit.ui.observe("story.graph.createMenu");
        if (entries.empty())
            ImGui::TextDisabled("%s",label("Add project commands to create actions.","先加入專案指令才能建立動作。"));
        // The shared canvas supplies Frame All and the F shortcut below this line.
        ImGui::Separator();
    };
    const auto remove=[&](const std::vector<ui::NodeGraphId>& selection) {
        if (selection.empty()) return;
        operation="story.graph.remove";
        for (auto id : selection) request["nodes"].push_back(nodes.at(id-1).at("id"));
    };
    graphHooks.removeNodes=remove;
    graphHooks.drawNodeContext=[&](ui::NodeGraphId nodeId) {
        const auto& name=nodes.at(nodeId-1).at("id");
        const auto menu=[&](const char* title,const char* key,bool enabled=true,const char* shortcut=nullptr) {
            const bool clicked=ImGui::MenuItem(title,shortcut,false,enabled);
            edit.ui.observe(std::string("story.graph.context.")+key);
            return clicked;
        };
        if (menu(label("Set as Entry Node","設為起始節點"),"entry",name!=document.at("start"))) {
            operation="story.graph.entry";
            request={{"node",name}};
        }
        if (menu(label("Duplicate","複製節點"),"duplicate")) {
            const auto it=std::find_if(graph.nodes.begin(),graph.nodes.end(),[&](const auto& row){return row.id==nodeId;});
            const auto bounds=ui::NodeGraphCanvas::layout(graph).nodes.at(it-graph.nodes.begin());
            operation="story.graph.duplicate";
            request={{"node",name},{"x",bounds.min.x+28.F},{"y",bounds.max.y+24.F}};
        }
        if (menu(label("Play From Here","從這裡播放"),"play")) {
            operation="story.preview.play";
            request={{"node",name},{"seconds",0.}};
        }
        auto edges=view.incident(document,nodeId,ui::noGraphId,false);
        if (menu(label("Disconnect All","中斷所有連線"),"disconnect",!edges.empty())) {
            operation="story.graph.disconnect";
            request={{"edges",std::move(edges)}};
        }
        ImGui::Separator();
        if (menu(label("Delete","刪除"),"delete",nodes.size()>1,"Del")) remove({nodeId});
    };
    graphHooks.validate=[&](auto from,auto output,auto to,auto input) {
        const auto args=view.connect(nodes,from,output,to,input);
        if (args.empty()) return std::string(label("The port changed.","連接埠已變更。"));
        const auto problem=routeProblem(document,args,*view.catalog(),view.standalone());
        return std::string(message(problem));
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
    auto graphArea=ImGui::GetContentRegionAvail();
    graphArea.y=std::max(graphArea.y,140.F*edit.ui.dpi);
    story::frameTallNode(graph,state,graphArea.y/edit.ui.dpi);
    state = drawSharedWidget([&] {
        return ui::NodeGraphCanvas::draw("story.graph.canvas", graph, state, graphArea, graphHooks);
    });
    if (!operation.empty() && !request.empty()) {
        if (operation!="story.preview.play") request["generation"]=graphHooks.revision;
        if (edit.apply(operation,std::move(request)) && operation!="story.graph.arrange") {
            state.selectedEdge=ui::noGraphId;
            if (operation=="story.graph.remove" || operation=="story.graph.create" || operation=="story.graph.duplicate") {
                state.selection.clear();
                state.selectedNode=ui::noGraphId;
                state.focus=operation=="story.graph.duplicate" ? ui::GraphFocus::Selected : ui::GraphFocus::None;
            }
        }
    } else if (state.drag.mode==ui::NodeGraphDrag::Mode::Idle && state.selectedNode!=ui::noGraphId &&
               state.selectedNode!=view.find(edit.id) && state.selectedNode<=nodes.size()) {
        const auto focus=state.focus;
        select(nodes.at(state.selectedNode - 1).at("id"));
        state.focus=focus;
    }
    edit.ui.observe("story.graph");
}
} // namespace azurerender::story
