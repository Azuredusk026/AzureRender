#include "StoryLineInspector.hpp"
#include "StoryLabels.hpp"
#include "StoryGraphView.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Widgets.hpp"

namespace azurerender::story {

void LineInspector::dialogue(const NodeEdit& edit) {
    if (ui::inputTextMultiline(story::label("Dialogue","對話"), text_, {0, 88 * edit.ui.dpi})) edit.patch("text", text_, "story.text");
    edit.ui.observe("story.dialogue");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
}

void LineInspector::draw(const NodeEdit& edit,const Json& document,const Json& line,
                         const GraphView& graph,bool layered,bool dialogueOnly) {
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
    if (dialogueOnly) return dialogue(edit);
    if (document.contains("cast") && ImGui::BeginCombo(story::label("Speaker actor","說話角色"), line.value("speakerActor", "Narrator").c_str())) {
        for (const auto& actor : document.at("cast").items())
            if (ImGui::Selectable(actor.key().c_str(), line.value("speakerActor", "") == actor.key()))
                edit.patch("speakerActor", actor.key(), "story.speaker.actor");
        ImGui::EndCombo();
    }
    if (ui::inputText(story::label("Speaker","說話者"), speaker_)) edit.patch("speaker", speaker_, "story.speaker");
    edit.ui.observe("story.speaker");
    if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    dialogue(edit);
    const bool choices=line.contains("choices") && !line.at("choices").empty();
    bool ending=line.value("ending",false);
    if (!graph.standalone()) {
        ImGui::BeginDisabled(line.contains("next") || line.contains("link") || choices);
        if (ImGui::Checkbox(story::label("Ending","結局"),&ending)) edit.patch("ending",ending);
        edit.ui.observe("story.ending");
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s",story::label("Mark an intentional conclusion after clearing the next node, activity and choices.","清除後續節點、活動和選項後即可設為結局。"));
    } else if (ending) {
        ImGui::TextDisabled("%s",label("Ends here until connected.","連接下一句前，故事會在此結束。"));
    }
    ImGui::SeparatorText(story::label("Branches","分支"));
    if (!ending || graph.standalone()) {
        ImGui::TextDisabled("%s",line.contains("link") ? label("Activity","活動") : label("Next Node","下一個節點"));
        drawRoute(edit,graph,document.at("nodes"),line);
        const auto count=choices ? line.at("choices").size() : 0;
        if (ui::button(story::label("+ Add Choice","+ 新增選項"),{ui::ButtonVariant::Default,false,count>=document.value("choiceSlots",512u)}))
            edit.apply("story.graph.add-choice",{{"node",edit.id},{"generation",edit.revision},{"index",count},
                       {"value",{{"text",story::label("Option ","選項 ")+std::to_string(count+1)}}}});
        edit.ui.observe("story.branch.add");
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(count));
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            const auto& choice=line.at("choices").at(i);
            const auto number=std::to_string(i+1);
            ImGui::PushID(static_cast<int>(i));
            ImGui::Separator();
            if (ImGui::SmallButton(story::label("Remove Choice","移除選項")))
                edit.apply("story.choice.edit",{{"node",edit.id},{"action","remove"},{"index",i},{"expected",choice}});
            edit.ui.observe("story.branch.remove."+number);
            ImGui::SameLine();
            const auto& label=choice.at("text").get_ref<const std::string&>();
            ImGui::Text("%s  %s",number.c_str(),label.substr(0,label.find_first_of("\r\n")).c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s",choice.value("id",number).c_str(),label.c_str());
            drawRoute(edit,graph,document.at("nodes"),choice,"choice."+number);
            ImGui::PopID();
        }
    } else ImGui::TextDisabled(story::label("This ending has no outgoing dialogue.","結局沒有後續對話。"));
    if (document.contains("hotspots")) for (const auto& area : document.at("hotspots")) {
        if (area.contains("source") && area.at("source")!=edit.id) continue;
        const auto& id=area.at("id").get_ref<const std::string&>();
        ImGui::TextDisabled(story::label("Hotspot  %s  %s","熱點  %s  %s"),id.c_str(),area.value("label","").c_str());
        drawRoute(edit,graph,document.at("nodes"),{{"next",area.value("node","")}},"hotspot."+id);
    }
    if (layered) layers.draw(edit,document,line);
    else {
        float duration = line.at("duration").get<float>();
        if (ImGui::DragFloat(story::label("Duration","持續時間"),&duration,.05F,0.F,86400.F,"%.2f s"))
            edit.patch("duration",duration,"story.duration");
        if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
    }
}
} // namespace azurerender::story
