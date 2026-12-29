#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/panels/LayeredPreviewControls.hpp"
#include "editor/EditorSession.hpp"

namespace azurerender::narrative {
void drawSequence(EditorSession& session, const EditorPanelUi& ui) {
    const auto& observeWidget = ui.observe;
    const auto row = [&](const char* label) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1);
    };
    const auto& sequence = narrative::sequence(session);
    if (!sequence.error().empty()) ImGui::TextWrapped("Sequence: %s", sequence.error().c_str());
    if (!sequence.nodes().empty()) {
        const bool showSequence = ImGui::CollapsingHeader("Sequence Preview", ImGuiTreeNodeFlags_DefaultOpen);
        observeWidget("workbench.sequence");
        if (showSequence) {
            const auto& selected = sequence.cursor();
            const auto seek = [&](const std::string& id, double seconds, const std::string& merge = {}) {
                session.edit("workbench.sequence.seek", {{"node", id}, {"seconds", seconds}}, merge);
            };
            row("Node");
            if (ImGui::BeginCombo("##sequenceNode", selected.id.empty() ? "Level pose" : selected.id.c_str())) {
                if (ImGui::Selectable("Level pose", selected.id.empty()) && !selected.id.empty()) seek("", 0);
                observeWidget("workbench.sequence.clear");
                unsigned index = 0;
                for (const auto& node : sequence.nodes()) {
                    ImGui::PushID(static_cast<int>(index));
                    if (ImGui::Selectable(node.id.c_str(), node.id == selected.id)) seek(node.id, 0);
                    observeWidget("workbench.sequence.node." + std::to_string(index++));
                    if (node.id == selected.id) ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            observeWidget("workbench.sequence.node");
            const auto& nodes = sequence.nodes();
            const auto it = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n.id == selected.id; });
            if (it != nodes.end()) {
                float seconds = static_cast<float>(selected.seconds);
                row("Time");
                if (ImGui::SliderFloat("##sequenceTime", &seconds, 0.F, static_cast<float>(std::max(.1, it->duration)),
                                       "%.2f s", ImGuiSliderFlags_AlwaysClamp))
                    seek(it->id, seconds, "workbench.sequence.time");
                observeWidget("workbench.sequence.time");
                if (ImGui::IsItemDeactivatedAfterEdit()) session.edit("history.end-edit");
                drawLayeredPreviewControls(session, [&](const std::string& id) { observeWidget("workbench." + id); });
            }
        }
    }
}
} // namespace azurerender::narrative
