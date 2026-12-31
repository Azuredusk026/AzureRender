#include "StoryCommandPanel.hpp"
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
    if (ui::button("+ Command",{ui::ButtonVariant::Primary})) {
        search_.clear();
        ImGui::OpenPopup("##commands");
    }
    edit.ui.observe("story.command.add");
    ImGui::SetNextWindowSizeConstraints({258*dpi,0},{412*dpi,420*dpi});
    if (!ImGui::BeginPopup("##commands")) return {};
    ui::inputText("Find",search_);
    edit.ui.observe("story.command.search");
    std::map<std::string,std::vector<const narrative::CommandSchema*>> categories;
    for (const auto& [id,schema] : catalog->entries()) {
        if (search_.empty() || id.find(search_)!=id.npos ||
            schema.title.find(search_)!=id.npos || schema.category.find(search_)!=id.npos)
            categories[schema.category].push_back(&schema);
    }
    std::string selected;
    for (const auto& [name,entries] : categories) {
        ImGui::SeparatorText(name.c_str());
        for (const auto* entry : entries) {
            ImGui::PushID(entry->id.c_str());
            ImGui::ColorButton("##color",commandTint(entry->rgb),
                ImGuiColorEditFlags_NoTooltip|ImGuiColorEditFlags_NoDragDrop,{12*dpi,12*dpi});
            ImGui::SameLine();
            const auto label=entry->title==entry->id ? entry->id : entry->title+"  /  "+entry->id;
            if (ImGui::Selectable(label.c_str())) selected=entry->id;
            edit.ui.observe("story.command.create."+entry->id);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",entry->handler.c_str());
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
    ImGui::TextColored(commandTint(schema.rgb),"%s / %s",schema.category.c_str(),schema.title.c_str());
    ImGui::TextDisabled("%s",schema.handler.c_str());
    if (!schema.parameters.entries().empty()) {
        ImGui::SeparatorText("Parameters");
        const bool valid=commandFields(edit.session.context(),schema.parameters,params_,
            [&](const std::string& name){ edit.ui.observe("story.command.param."+name); });
        if (ui::button("Apply",{ui::ButtonVariant::Primary,false,!valid || params_==call.at("params")}))
            edit.apply("story.command.params",{{"node",node_},{"type",schema.id},
                        {"expected",call.at("params")},{"params",params_}});
        edit.ui.observe("story.command.apply");
        ImGui::SameLine();
        if (ui::button("Reset")) params_=schema.parameters.defaults();
        edit.ui.observe("story.command.reset");
    }
    ImGui::SeparatorText("输入 · 只读");
    for (const auto& input : schema.inputs) ImGui::TextDisabled("%s  /  %s",input.label.c_str(),input.id.c_str());
    ImGui::SeparatorText("Branches · 只读");
    ImGui::TextDisabled("点击目标定位，拖动端口改向");
    for (const auto& output : schema.outputs) {
        const auto& route=call.at("routes").at(output.id);
        ImGui::PushID(output.id.c_str());
        ImGui::TextUnformatted(output.label.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s",output.id.c_str());
        drawRoute(edit,graph,nodes,route,output.id);
        ImGui::PopID();
    }
    ImGui::PopID();
}
} // namespace azurerender::story
