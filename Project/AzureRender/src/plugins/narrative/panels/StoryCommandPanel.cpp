#include "NarrativeWorkspace.hpp"
#include "StoryCommandWidgets.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include "narrative/CommandValidation.hpp"
#include "ui/Widgets.hpp"

#include <algorithm>
#include <map>

namespace azurerender {
using Json=nlohmann::json;

namespace story {
struct CommandDraft {
    std::string node, search;
    Json params;
};
}

bool NarrativeWorkspace::commandEdit(const std::string& id, Json request) {
    const auto result=session_->edit(id,std::move(request));
    if (!result) { storyError_=session_->lastError(); return false; }
    storySnapshotRevision_=0;
    storyError_.clear();
    return true;
}

bool NarrativeWorkspace::drawCommandCatalog(const Json& node) {
    const auto& catalog=narrative::source(*session_).commands();
    if (catalog.entries().empty()) return false;
    if (!commands_) commands_=std::make_shared<story::CommandDraft>();
    auto& draft=*commands_;
    if (ui::button("+ Command",{ui::ButtonVariant::Primary})) {
        draft.search.clear();
        ImGui::OpenPopup("##commands");
    }
    observeWidget("story.command.add");
    ImGui::SetNextWindowSizeConstraints({258*dpi_,0},{412*dpi_,420*dpi_});
    if (!ImGui::BeginPopup("##commands")) return false;
    ui::inputText("Find",draft.search);
    observeWidget("story.command.search");
    std::map<std::string,std::vector<const narrative::CommandSchema*>> categories;
    for (const auto& [id,schema] : catalog.entries()) {
        if (draft.search.empty() || id.find(draft.search)!=id.npos ||
            schema.title.find(draft.search)!=id.npos || schema.category.find(draft.search)!=id.npos)
            categories[schema.category].push_back(&schema);
    }
    std::string selected;
    for (const auto& [name,entries] : categories) {
        ImGui::SeparatorText(name.c_str());
        for (const auto* entry : entries) {
            ImGui::PushID(entry->id.c_str());
            ImGui::ColorButton("##color",story::commandTint(entry->rgb),
                ImGuiColorEditFlags_NoTooltip|ImGuiColorEditFlags_NoDragDrop,{12*dpi_,12*dpi_});
            ImGui::SameLine();
            const auto label=entry->title==entry->id ? entry->id : entry->title+"  /  "+entry->id;
            if (ImGui::Selectable(label.c_str())) selected=entry->id;
            observeWidget("story.command.create."+entry->id);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s",entry->handler.c_str());
            ImGui::PopID();
        }
    }
    ImGui::EndPopup();
    if (selected.empty()) return false;
    const auto& graph=*narrative::sequence(*session_).graph();
    auto next=graph.nodes().size()+1;
    std::string id;
    do { id="cmd-"+std::to_string(next++); } while (graph.contains(id));
    if (!commandEdit("story.command.insert",{{"node",node.at("id")},{"type",selected},{"id",id}})) return false;
    // Display the new node without adding a second entry to content history.
    narrative::sequence(*session_).seek({id,0});
    storyDraftNode_=id;
    storyGraphState_.focus=ui::GraphFocus::Selected;
    return true;
}

void NarrativeWorkspace::drawCommandInspector(const Json& node, const Json& nodes) {
    const auto& catalog=narrative::source(*session_).commands();
    const auto& call=node.at("command");
    const auto& schema=catalog.at(call.at("type"));
    if (!commands_) commands_=std::make_shared<story::CommandDraft>();
    auto& edit=*commands_;
    if (node.at("id")!=edit.node) {
        edit.node=node.at("id");
        edit.params=call.at("params");
    }
    ImGui::PushID(edit.node.c_str());
    ImGui::TextColored(story::commandTint(schema.rgb),"%s / %s",schema.category.c_str(),schema.title.c_str());
    ImGui::TextDisabled("%s",schema.handler.c_str());
    if (!schema.parameters.entries().empty()) {
        ImGui::SeparatorText("Parameters");
        const bool valid=story::commandFields(schema.parameters,edit.params,
            [&](const std::string& name){ observeWidget("story.command.param."+name); });
        if (ui::button("Apply",{ui::ButtonVariant::Primary,false,!valid || edit.params==call.at("params")}))
            commandEdit("story.command.params",{{"node",edit.node},{"type",schema.id},
                        {"expected",call.at("params")},{"params",edit.params}});
        observeWidget("story.command.apply");
        ImGui::SameLine();
        if (ui::button("Reset")) edit.params=schema.parameters.defaults();
        observeWidget("story.command.reset");
    }
    ImGui::SeparatorText("Branches");
    for (const auto& output : schema.outputs) {
        const auto& route=call.at("routes").at(output.id);
        const auto& target=route.at("next").get_ref<const std::string&>();
        const auto& input=route.at("input").get_ref<const std::string&>();
        ImGui::PushID(output.id.c_str());
        ImGui::TextUnformatted(output.label.c_str());
        const auto label=target+"  /  "+input;
        ImGui::SetNextItemWidth(-1);
        const auto choose=[&](const std::string& id,const std::string& pin) {
            const auto name=id+"  /  "+pin;
            if (ImGui::Selectable(name.c_str(),id==target && pin==input))
                commandEdit("story.graph.route",{{"node",edit.node},{"output",output.id},
                          {"expected",route},{"next",id},{"input",pin}});
            observeWidget("story.command.target."+output.id+"."+id+"."+pin);
        };
        if (ImGui::BeginCombo("##route",label.c_str())) {
            for (const auto& other : nodes) {
                const auto& id=other.at("id").get_ref<const std::string&>();
                if (other.contains("command")) {
                    const auto& next=catalog.at(other.at("command").at("type"));
                    for (const auto& entry : next.inputs) choose(id,entry.id);
                } else choose(id,"in");
            }
            ImGui::EndCombo();
        }
        observeWidget("story.command.output."+output.id);
        ImGui::PopID();
    }
    ImGui::PopID();
}
} // namespace azurerender
