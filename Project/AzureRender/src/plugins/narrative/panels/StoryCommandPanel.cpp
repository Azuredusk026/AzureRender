#include "StoryCommandPanel.hpp"
#include "StoryLabels.hpp"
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

std::string CommandPanel::create(const NodeEdit& edit,const GraphView& graph) {
    const auto& catalog=graph.catalog();
    if (!catalog || catalog->entries().empty()) return {};
    const auto dpi=edit.ui.dpi;
    if (ui::button(story::label("+ Command","+ 指令"),{ui::ButtonVariant::Primary})) {
        search_.clear();
        ImGui::OpenPopup("##commands");
    }
    edit.ui.observe("story.command.add");
    ImGui::SetNextWindowSizeConstraints({258*dpi,0},{412*dpi,420*dpi});
    if (!ImGui::BeginPopup("##commands")) return {};
    ui::inputText(story::label("Find","搜尋"),search_);
    edit.ui.observe("story.command.search");
    std::map<std::string,std::vector<const narrative::CommandSchema*>> categories;
    for (const auto& [id,schema] : catalog->entries()) {
        const bool translatedMatch=graph.standalone() &&
            (std::string(label("Wait","等待")).find(search_)!=id.npos ||
             std::string(label("Timing","時間")).find(search_)!=id.npos);
        if (search_.empty() || translatedMatch || id.find(search_)!=id.npos ||
            schema.title.find(search_)!=id.npos || schema.category.find(search_)!=id.npos)
            categories[schema.category].push_back(&schema);
    }
    std::string selected;
    for (const auto& [name,entries] : categories) {
        ImGui::SeparatorText(graph.standalone() ? label("Timing","時間") : name.c_str());
        for (const auto* entry : entries) {
            ImGui::PushID(entry->id.c_str());
            ImGui::ColorButton("##color",commandTint(entry->rgb),
                ImGuiColorEditFlags_NoTooltip|ImGuiColorEditFlags_NoDragDrop,{12*dpi,12*dpi});
            ImGui::SameLine();
            const auto title=graph.standalone() ? std::string(label("Wait","等待")) : entry->title;
            if (ImGui::Selectable(title.c_str())) selected=entry->id;
            edit.ui.observe("story.command.create."+entry->id);
            ImGui::PopID();
        }
    }
    ImGui::EndPopup();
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
        if (ui::button(story::label("Apply","套用"),{ui::ButtonVariant::Primary,false,!valid || params_==call.at("params")}))
            edit.apply("story.command.params",{{"node",node_},{"type",schema.id},
                        {"expected",call.at("params")},{"params",params_}});
        edit.ui.observe("story.command.apply");
        ImGui::SameLine();
        if (ui::button(story::label("Reset","重設"))) params_=schema.parameters.defaults();
        edit.ui.observe("story.command.reset");
    }
    ImGui::SeparatorText(story::label("Inputs","輸入"));
    for (const auto& input : schema.inputs) ImGui::TextDisabled("%s",graph.standalone() ? label("In","輸入") : input.label.c_str());
    ImGui::SeparatorText(story::label("Outputs","輸出"));
    ImGui::TextWrapped("%s",story::label("Click a target to locate it. Drag a port to change it.","按一下目標以前往該節點。拖曳連接埠即可改變目標。"));
    for (const auto& output : schema.outputs) {
        const auto& route=call.at("routes").at(output.id);
        ImGui::PushID(output.id.c_str());
        ImGui::TextUnformatted(graph.standalone() ? label("Done","完成") : output.label.c_str());
        drawRoute(edit,graph,nodes,route,output.id);
        ImGui::PopID();
    }
    ImGui::PopID();
}
} // namespace azurerender::story
