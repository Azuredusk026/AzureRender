#include "StoryNodeEdit.hpp"
#include "StoryGraphView.hpp"
#include "StoryLabels.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include <imgui.h>

namespace azurerender::story {
using Json = nlohmann::json;

bool NodeEdit::apply(const std::string& operation, Json request, const std::string& merge) const {
    const auto result = session.edit(operation,std::move(request),merge);
    if (!result) { error=session.lastError(); return false; }
    if (operation=="story.graph.create" || operation=="story.graph.duplicate")
        id=result.value.at("node").get<std::string>();
    error.clear();
    revision=0;
    return true;
}

bool NodeEdit::patch(const std::string& field, const Json& value, const std::string& merge) const {
    return apply("story.node.patch",{{"node",id},{"field",field},{"value",value}},merge);
}

void drawRoute(const NodeEdit& edit, const GraphView& graph, const Json& nodes,
               const Json& edge, const std::string& output) {
    const auto next=graph.destination(edge);
    const auto id=graph.find(next);
    const auto key=output.empty() ? "story.next" : "story.command.output."+output;
    if (id==ui::noGraphId) {
        ImGui::TextDisabled("%s",label("Not connected","未連線"));
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s",label("Drag a connection on the graph.","在節點圖上拖曳連線。"));
    } else {
        const auto& inputs=graph.inputs(nodes.at(id-1));
        const auto pin=edge.value("input",inputs.front().id);
        std::string title=(edge.contains("link") ? edge.at("link").get<std::string>()+" / " : "")+next;
        if (inputs.size()>1) for (const auto& port : inputs)
            if (port.id==pin) title+="  →  "+port.label;
        ImGui::PushID(key.c_str());
        if (ImGui::Selectable(title.c_str()) && edit.locate) *edit.locate=next;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(label("Go to %s. Drag the port to reroute.","前往 %s。拖曳連接埠來改變連線。"),next.c_str());
        ImGui::PopID();
    }
    edit.ui.observe(key);
}

} // namespace azurerender::story
