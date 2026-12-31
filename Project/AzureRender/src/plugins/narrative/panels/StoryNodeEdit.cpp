#include "StoryNodeEdit.hpp"
#include "StoryGraphView.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "narrative/NarrativeCommandRegistry.hpp"
#include <imgui.h>

namespace azurerender::story {
using Json = nlohmann::json;

bool NodeEdit::apply(const std::string& operation, Json request, const std::string& merge) const {
    const auto result = session.edit(operation,std::move(request),merge);
    if (!result) { error=session.lastError(); return false; }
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
        ImGui::TextDisabled("未连接 · 从画布拖线");
    } else {
        const auto pin=edge.value("input",graph.inputs(nodes.at(id-1)).front().id);
        const auto label=(edge.contains("link") ? edge.at("link").get<std::string>()+" / " : "")+
                         next+"  →  "+pin;
        ImGui::PushID(key.c_str());
        if (ImGui::Selectable(label.c_str()) && edit.locate) *edit.locate=next;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("定位到 %s · 在画布拖线改向",next.c_str());
        ImGui::PopID();
    }
    edit.ui.observe(key);
}

} // namespace azurerender::story
