#include "StoryLineInspector.hpp"
#include "StoryGraphView.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Widgets.hpp"

namespace azurerender::story {

void LineInspector::draw(const NodeEdit& edit,const Json& document,const Json& line,
                         const GraphView& graph,bool layered) {
    // A restored revision must replace even nonempty drafts. Moving between
    // nodes must not carry an actor or an unfinished input to the next line.
    if (id_!=edit.id || revision_!=edit.revision) {
        if (id_!=edit.id) layers.actor.clear();
        id_=edit.id;
        revision_=edit.revision;
        speaker_=graphSpeaker(document,line);
        text_=line.value("text",std::string{});
        if (layered) layers.load(document,line);
    }
    if (document.contains("cast") && ImGui::BeginCombo("Speaker actor", line.value("speakerActor", "Narrator").c_str())) {
        for (const auto& actor : document.at("cast").items())
            if (ImGui::Selectable(actor.key().c_str(), line.value("speakerActor", "") == actor.key()))
                edit.patch("speakerActor", actor.key(), "story.speaker.actor");
        ImGui::EndCombo();
    }
    if (ui::inputText("Speaker", speaker_)) edit.patch("speaker", speaker_, "story.speaker");
    edit.ui.observe("story.speaker");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    if (ui::inputTextMultiline("Dialogue", text_, {0, 88 * edit.ui.dpi})) edit.patch("text", text_, "story.text");
    edit.ui.observe("story.dialogue");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    const bool choices=line.contains("choices") && !line.at("choices").empty();
    bool ending=line.value("ending",false);
    ImGui::BeginDisabled(line.contains("next") || line.contains("link") || choices);
    if (ImGui::Checkbox("Ending",&ending)) edit.patch("ending",ending);
    edit.ui.observe("story.ending");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Mark an intentional conclusion after clearing the next node, activity and choices.");
    if (!line.contains("link") && !ending) drawRoute(edit,graph,document.at("nodes"),line);
    if (layered) layers.draw(edit,document,line);
    else {
        float duration = line.at("duration").get<float>();
        if (ImGui::DragFloat("Duration",&duration,.05F,0.F,86400.F,"%.2f s"))
            edit.patch("duration",duration,"story.duration");
        if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    }
}
} // namespace azurerender::story
