#include "StoryCommandPanel.hpp"
#include "StoryControls.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "StoryCommandWidgets.hpp"
#include "StoryGraphView.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "ui/Widgets.hpp"

#include <algorithm>
#include <map>

namespace azurerender::story {
using Json=nlohmann::json;

std::string CommandPanel::create(const NodeEdit& edit,GraphView& graph,const Json& document) {
    const auto dpi=edit.ui.dpi;
    const auto* add=label("+ Node  ","+ 節點  ");
    if (ui::button(add,{ui::ButtonVariant::Default,false,false,
            label("Add dialogue, a choice or an action. You can also right-click the canvas.",
                  "新增對話、選項或動作。也可以在畫布上按右鍵。"),{ui::buttonWidth(add)+12*dpi,0}})) {
        search_.Clear();
        ImGui::OpenPopup("##node-types");
    }
    edit.ui.observe("story.node.add");
    dropdownIndicator("##node-types",dpi,420*dpi);
    ImGui::SetNextWindowSizeConstraints({258*dpi,0},{412*dpi,420*dpi});
    if (!ImGui::BeginPopup("##node-types")) return {};
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ui::searchField("##filter",label("Search node types...","搜尋節點類型…"),search_,235*dpi);
    edit.ui.observe("story.command.search");
    std::string kind,selected;
    bool matches=false;
    const auto option=[&](const char* type,const char* title,const char* help,bool enabled=true) {
        if (!search_.PassFilter(title) && !search_.PassFilter(type)) return;
        matches=true;
        if (ImGui::MenuItem(title,nullptr,false,enabled)) kind=type;
        edit.ui.observe(std::string("story.node.create.")+type);
        hint(help);
    };
    option("dialogue",label("Dialogue Line","對話"),label("Add a line after this node.","在此節點後新增對話。"));
    const bool branches=document.value("choiceSlots",512u)>0;
    option("choice",label("Choice / Branch","選項 / 分支"),branches ?
           label("Add a branching line, then connect its outputs.","新增分支對話，再連接輸出。") :
           label("This story has no choice slots.","此故事沒有可用的選項欄位。"),branches);
    std::map<std::string,std::vector<const narrative::CommandSchema*>> categories;
    if (const auto& catalog=graph.catalog()) for (const auto& [id,schema] : catalog->entries()) {
        const auto* title=graph.standalone() ? label("Wait","等待") : schema.title.c_str();
        const auto* category=graph.standalone() ? label("Timing","時間") : schema.category.c_str();
        if (search_.PassFilter(title) || search_.PassFilter(id.c_str()) || search_.PassFilter(category) ||
            search_.PassFilter(label("Command / Action","指令 / 動作")))
            categories[category].push_back(&schema);
    }
    for (const auto& [name,entries] : categories) {
        ImGui::SeparatorText(name.c_str());
        for (const auto* entry : entries) {
            ui::ScopedId item(entry->id.c_str());
            const auto* title=graph.standalone() ? label("Wait","等待") : entry->title.c_str();
            if (ImGui::MenuItem(title)) selected=entry->id;
            edit.ui.observe("story.command.create."+entry->id);
            hint(label("Insert this action into the selected path.","在所選路徑插入此動作。"));
        }
    }
    if (!matches && categories.empty()) ImGui::TextDisabled("%s",label("No matching nodes.","沒有相符的節點。"));
    ImGui::EndPopup();
    if (!kind.empty()) {
        const auto id=graph.find(edit.id);
        const auto& page=graph.page(document,id);
        const auto layout=ui::NodeGraphCanvas::layout(page);
        ImVec2 point{};
        // Keep new cards clear of both automatic and hand-authored positions.
        for (std::size_t i=0;i<page.nodes.size();++i) {
            if (page.nodes[i].id==id) point.x=layout.nodes[i].min.x;
            point.y=std::max(point.y,layout.nodes[i].max.y+24.F);
        }
        if (edit.apply("story.graph.create",{{"node",edit.id},{"kind",kind},{"generation",edit.revision},
                       {"x",point.x},{"y",point.y}})) return edit.id;
    }
    // Inserting from the outline preserves the existing path. The canvas
    // context menu creates an unconnected command at the pointer.
    if (selected.empty()) return {};
    auto next=graph.order().size()+1;
    std::string id;
    do { id="cmd-"+std::to_string(next++); } while (graph.find(id)!=ui::noGraphId);
    if (!edit.apply("story.command.insert",{{"node",edit.id},{"type",selected},{"id",id}})) return {};
    return id;
}

void CommandPanel::inspect(const NodeEdit& edit,const GraphView& graph,const Json& call,const Json& nodes) {
    const auto& schema=graph.catalog()->at(call.at("type"));
    if (edit.id!=node_ || revision_!=edit.revision) {
        node_=edit.id;
        revision_=edit.revision;
        params_=call.at("params");
    }
    ImGui::PushID(node_.c_str());
    ImGui::TextColored(commandTint(schema.rgb),"%s",graph.standalone() ? label("Wait","等待") : schema.title.c_str());
    if (!schema.parameters.entries().empty()) {
        ImGui::SeparatorText(story::label("Parameters","參數"));
        const bool valid=commandFields(edit.session.context(),schema.parameters,params_,
            [&](const std::string& name){ edit.ui.observe("story.command.param."+name); });
        if (ui::button(label("Apply","套用"),{ui::ButtonVariant::Default,false,!valid || params_==call.at("params"),
                !valid ? label("Correct the invalid parameters first.","請先修正無效參數。") :
                label("Apply changed parameter values to this node.","將已修改的參數套用到此節點。")}))
            edit.apply("story.command.params",{{"node",node_},{"type",schema.id},
                        {"expected",call.at("params")},{"params",params_}});
        edit.ui.observe("story.command.apply");
        ImGui::SameLine();
        if (ui::button(label("Reset","重設"),{ui::ButtonVariant::Default,false,params_==schema.parameters.defaults(),
                label("Restore the default parameters before applying.","還原預設參數，按套用後生效。")}))
            params_=schema.parameters.defaults();
        edit.ui.observe("story.command.reset");
    }
    ImGui::SeparatorText(label("Connections","連線"));
    {
        PropertyTable ports("command.ports");
        for (const auto& input : schema.inputs) {
            ui::ScopedId id(input.id.c_str());
            ports.row(label("Input","輸入"),[&] {
                ImGui::TextWrapped("%s",graph.standalone() ? label("Start","開始") : input.label.c_str());
            });
        }
        for (const auto& output : schema.outputs) {
            const auto& route=call.at("routes").at(output.id);
            ui::ScopedId id(output.id.c_str());
            ports.row(graph.standalone() ? label("Done","完成") : output.label.c_str(),[&] {
                drawRoute(edit,graph,nodes,route,output.id);
            });
        }
    }
    ImGui::PopID();
}
} // namespace azurerender::story
