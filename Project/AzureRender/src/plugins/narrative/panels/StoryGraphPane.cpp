#include "StoryGraphPane.hpp"
#include "StoryGraphView.hpp"
#include "StoryNodeEdit.hpp"
#include "StoryControls.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "plugins/narrative/authoring/StoryCommandEdits.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>

namespace azurerender::story {
using Json = nlohmann::json;

void drawOutline(const NodeEdit& edit,const Json& document,const SelectLine& select) {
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
                if (ImGui::BeginPopupContextItem()) {
                    const bool movable=id!=names.back();
                    if (ImGui::MenuItem(label("Move to End","移到末端"),nullptr,false,movable))
                        edit.apply("story.node.reorder",{{"node",id}});
                    edit.ui.observe("story.node.crud");
                    hint(movable ? label("Move this node to the end of its scene.","將此節點移至所屬場景的末端。") :
                                   label("This is the last node in its scene.","此節點已在所屬場景的末端。"));
                    const bool canRemove=document.at("nodes").size()>1;
                    if (ImGui::MenuItem(label("Delete Node","刪除節點"),nullptr,false,canRemove))
                        edit.apply("story.graph.remove",{{"generation",edit.revision},{"nodes",{id}}});
                    hint(canRemove ? label("Remove this node and its connections.","移除此節點與連線。") :
                                     label("A story needs at least one node.","故事至少需要一個節點。"));
                    ImGui::EndPopup();
                }
            }
        }
        ImGui::TreePop();
    }
}

void drawGraphPane(const NodeEdit& edit,const Json& document,GraphView& view,
                   ui::NodeGraphCanvasState& state,const std::string& pinned,const SelectLine& select,bool pending) {
    const auto& nodes=document.at("nodes");
    ui::NodeGraphEditHooks graphHooks;
    graphHooks.revision=edit.revision;
    graphHooks.emptyHint=label("Right-click the canvas to create a node.","在畫布空白處按右鍵即可建立節點。");
    const auto& graph=view.page(document,view.find(edit.id),view.find(pinned));
    const auto& report=view.report();
    std::string operation;
    Json request;
    graphHooks.drawBackgroundContext=[&](ImVec2 graphPos) {
        if (ImGui::IsWindowAppearing()) view.createFilter.clear();
        std::vector<ui::NodeCreateEntry> types{
            {"dialogue",label("Dialogue Line","對話"),{}},
            {"choice",label("Choice / Branch","選項 / 分支"),{}}
        };
        if (const auto& catalog=view.catalog()) for (const auto& [id,schema] : catalog->entries()) {
            std::string title=label("Command / Action","指令 / 動作");
            title+=" · "+(view.standalone() ? std::string(label("Wait","等待")) : schema.title);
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
        if (!view.catalog() || view.catalog()->entries().empty())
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
        const auto menu=[&](const char* title,const char* key,const char* help,bool enabled=true,const char* shortcut=nullptr) {
            const bool clicked=ImGui::MenuItem(title,shortcut,false,enabled);
            edit.ui.observe(std::string("story.graph.context.")+key);
            hint(help);
            return clicked;
        };
        if (menu(label("Set as Entry Node","設為起始節點"),"entry",
                 label("Start the story at this node.","從此節點開始故事。"),name!=document.at("start"))) {
            operation="story.graph.entry";
            request={{"node",name}};
        }
        if (menu(label("Duplicate","複製節點"),"duplicate",
                 label("Copy this node below the original.","在原節點下方建立副本。"))) {
            const auto it=std::find_if(graph.nodes.begin(),graph.nodes.end(),[&](const auto& row){return row.id==nodeId;});
            const auto bounds=ui::NodeGraphCanvas::layout(graph).nodes.at(it-graph.nodes.begin());
            operation="story.graph.duplicate";
            request={{"node",name},{"x",bounds.min.x+28.F},{"y",bounds.max.y+24.F}};
        }
        if (menu(label("Play From Here","從這裡播放"),"play",
                 label("Preview the story from this node.","從此節點預覽故事。"))) {
            operation="story.preview.play";
            request={{"node",name},{"seconds",0.}};
        }
        auto edges=view.incident(document,nodeId,ui::noGraphId,false);
        if (menu(label("Disconnect All","中斷所有連線"),"disconnect",
                 label("Detach all incoming and outgoing connections.","中斷所有輸入與輸出連線。"),!edges.empty())) {
            operation="story.graph.disconnect";
            request={{"edges",std::move(edges)}};
        }
        ImGui::Separator();
        if (menu(label("Delete","刪除"),"delete",nodes.size()>1 ?
                 label("Delete the node and its connections.","刪除節點與相關連線。") :
                 label("A story needs at least one node.","故事至少需要一個節點。"),nodes.size()>1,"Del")) remove({nodeId});
    };
    graphHooks.validate=[&](auto from,auto output,auto to,auto input) {
        const auto args=view.connect(nodes,from,output,to,input);
        if (args.empty()) return std::string(label("The port changed.","連接埠已變更。"));
        if (!view.catalog()) return std::string(label("Open the story in Edit mode.","請在編輯模式開啟故事。"));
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
    const bool first=view.standalone() && nodes.size()==1;
    const bool footer=first || pending || !report.is_null();
    if (footer) graphArea.y-=ImGui::GetTextLineHeightWithSpacing();
    graphArea.y=std::max(graphArea.y,100.F*edit.ui.dpi);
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
    if (pending) {
        ImGui::TextColored(ui::ThemeTokens::dark().warning,"%s",
            label("Connect outputs or choose Discard Draft in More.","請連接輸出，或在更多選項中放棄草稿。"));
        edit.ui.observe("story.graph.pending");
    } else if (!report.is_null()) {
        ImGui::TextDisabled(label("%zu errors   %zu warnings","%zu 個錯誤   %zu 個警告"),
            report.at("errors").get<std::size_t>(),report.at("warnings").get<std::size_t>());
    } else if (first) {
        ImGui::TextDisabled("%s",graphHooks.emptyHint.c_str());
        edit.ui.observe("story.graph.hint");
    }
}
} // namespace azurerender::story
