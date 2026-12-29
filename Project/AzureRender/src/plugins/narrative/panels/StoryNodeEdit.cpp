#include "StoryNodeEdit.hpp"
#include "StoryGraphView.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include <imgui.h>
#include <algorithm>

namespace azurerender::story {
using Json = nlohmann::json;

bool NodeEdit::apply(const std::string& operation, Json request, const std::string& merge) const {
    const auto result = session.edit(operation,std::move(request),merge);
    if (!result) { error=session.lastError(); return false; }
    error.clear();
    revision=0;
    return true;
}

void NodeEdit::patch(const std::string& field, const Json& value, const std::string& merge) const {
    apply("story.node.patch",{{"node",id},{"field",field},{"value",value}},merge);
}

void drawRoute(const NodeEdit& edit, const GraphView& graph, const Json& nodes,
               const Json& edge, const std::string& output) {
    const bool line=output.empty();
    const auto next=edge.value("next","");
    const auto pin=edge.value("input","");
    const auto summary=next.empty() ? "None" : pin.empty() ? next : next+" / "+pin;
    const auto key=line ? "story.next." : "story.command.target."+output+".";
    if (ImGui::BeginCombo(line ? "Next node" : "##route",summary.c_str())) {
        if (line) {
            if (ImGui::Selectable("None",next.empty()) && !next.empty()) edit.patch("next","");
            edit.ui.observe("story.next.clear");
        }
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(graph.inputCount()));
        int selected=-1;
        if (const auto target=graph.find(next); target!=ui::noGraphId) {
            const auto& inputs=graph.inputs(nodes.at(target-1));
            const auto current=std::find_if(inputs.begin(),inputs.end(),[&](const auto& port) {
                return pin.empty() || port.id==pin;
            });
            if (current!=inputs.end()) {
                selected=static_cast<int>(graph.firstInput(target)+(current-inputs.begin()));
                clip.IncludeItemByIndex(selected);
            }
        }
        while (clip.Step()) for (int row=clip.DisplayStart; row<clip.DisplayEnd; ++row) {
            const auto item=graph.inputAt(row);
            const auto& target=nodes.at(item.node-1);
            const auto& name=target.at("id").get_ref<const std::string&>();
            const auto& input=graph.inputs(target).at(item.port).id;
            const auto label=line && !target.contains("command") ? name : name+" / "+input;
            if (ImGui::Selectable(label.c_str(),row==selected) && row!=selected) {
                Json args{{"node",edit.id},{"next",name},{"input",input},
                          {"expected",{{"next",next},{"input",pin}}}};
                if (!line) args["output"]=output;
                edit.apply("story.graph.route",std::move(args));
            }
            edit.ui.observe(key+name+"."+input);
            if (row==selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    edit.ui.observe(line ? "story.next" : "story.command.output."+output);
}
} // namespace azurerender::story
