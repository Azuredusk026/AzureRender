#include "StoryLineInspector.hpp"
#include "StoryControls.hpp"
#include "StoryGraphView.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Widgets.hpp"

namespace azurerender::story {

void LineInspector::dialogue(const NodeEdit& edit) {
    // Soft wrapping keeps long lines legible without adding line breaks to the story.
    const auto resize=[](ImGuiInputTextCallbackData* data) {
        auto& draft=*static_cast<std::string*>(data->UserData);
        draft.resize(static_cast<std::size_t>(data->BufTextLen));
        data->Buf=draft.data();
        return 0;
    };
    if (ImGui::InputTextMultiline("##dialogue",text_.data(),text_.capacity()+1,{-1,88*edit.ui.dpi},
        ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_CallbackResize,resize,&text_))
        edit.patch("text",text_,"story.text");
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
    const bool choices=line.contains("choices") && !line.at("choices").empty();
    const auto count=choices ? line.at("choices").size() : 0;
    bool ending=line.value("ending",false);
    {
        PropertyTable fields("story.line");
        if (!dialogueOnly) {
            if (document.contains("cast")) fields.row(label("Actor","角色"),[&] {
                if (ImGui::BeginCombo("##actor",line.value("speakerActor",label("Narrator","旁白")).c_str())) {
                    for (const auto& actor : document.at("cast").items())
                        if (ImGui::Selectable(actor.key().c_str(),line.value("speakerActor","")==actor.key()))
                            edit.patch("speakerActor",actor.key(),"story.speaker.actor");
                    ImGui::EndCombo();
                }
                hint(label("Use a character from the cast as the speaker.","從角色清單選擇說話者。"));
            });
            fields.row(label("Speaker","說話者"),[&] { edit.ui.observe("story.label.speaker"); },[&] {
                if (ui::inputText("##speaker",speaker_)) edit.patch("speaker",speaker_,"story.speaker");
                edit.ui.observe("story.speaker");
                if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
            });
        }
        fields.row(label("Dialogue","對話"),[&] { edit.ui.observe("story.label.dialogue"); },[&] { dialogue(edit); });
        if (dialogueOnly) return;
        if (line.contains("duration")) fields.row(label("Duration","持續時間"),[&] { edit.ui.observe("story.label.duration"); },[&] {
            float duration=line.at("duration").get<float>();
            if (ImGui::DragFloat("##duration",&duration,.05F,0.F,86400.F,"%.2f s",ImGuiSliderFlags_AlwaysClamp))
                edit.patch("duration",duration,"story.duration");
            edit.ui.observe("story.duration");
            if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
        });
        if (!graph.standalone()) fields.row(label("Ending","結局"),[&] {
            ImGui::BeginDisabled(line.contains("next") || line.contains("link") || choices);
            if (ImGui::Checkbox("##ending",&ending)) edit.patch("ending",ending);
            edit.ui.observe("story.ending");
            ImGui::EndDisabled();
            hint(label("Clear the next node, activity and choices to mark this as an ending.",
                       "清除後續節點、活動和選項後即可設為結局。"));
        });
        if (!ending || graph.standalone()) {
            fields.row(line.contains("link") ? label("Activity","活動") : label("Next Node","下一個節點"),[&] {
                if (ending) {
                    ImGui::TextDisabled("%s",label("End of story","故事結束"));
                    hint(label("Drag a connection to continue the story.","拖曳連線來延續故事。"));
                    edit.ui.observe("story.next");
                } else drawRoute(edit,graph,document.at("nodes"),line);
            });
            fields.row(label("Branches","分支"),[&] { edit.ui.observe("story.label.branches"); },[&] {
                const bool full=count>=document.value("choiceSlots",512u);
                if (ui::button(label("+ Add Choice","+ 新增選項"),{ui::ButtonVariant::Default,false,full,full ?
                    label("This line has reached the choice limit.","此對話的選項數量已達上限。") :
                    label("Add an output and connect it on the graph.","新增輸出，再於節點圖中連線。"),{-1,0}}))
                    edit.apply("story.graph.add-choice",{{"node",edit.id},{"generation",edit.revision},{"index",count},
                               {"value",{{"text",label("Option ","選項 ")+std::to_string(count+1)}}}});
                edit.ui.observe("story.branch.add");
            });
        } else fields.row(label("Branches","分支"),[&] { edit.ui.observe("story.label.branches"); },[&] {
            ImGui::TextDisabled("%s",label("No outgoing dialogue","沒有後續對話"));
        });
    }

    // Each row has a fixed-height preview, so even a 512-choice branch can
    // skip off-screen destinations. Full text remains available on hover.
    if (choices) {
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(count));
        while (clip.Step()) for (int i=clip.DisplayStart; i<clip.DisplayEnd; ++i) {
            const auto& choice=line.at("choices").at(i);
            const auto number=std::to_string(i+1);
            ui::ScopedId item(i);
            PropertyTable branch("story.choice");
            const auto title=label("Choice ","選項 ")+number;
            branch.row(title.c_str(),[&] {
                const auto& text=choice.at("text").get_ref<const std::string&>();
                const auto* remove=label("Remove","移除");
                const auto width=std::max(1.F,ImGui::GetContentRegionAvail().x-ui::buttonWidth(remove)-ImGui::GetStyle().ItemSpacing.x);
                const auto p=ImGui::GetCursorScreenPos();
                ImGui::PushClipRect(p,{p.x+width,p.y+ImGui::GetFrameHeight()},true);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(text.substr(0,text.find_first_of("\r\n")).c_str());
                ImGui::PopClipRect();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s",choice.value("id",number).c_str(),text.c_str());
                ImGui::SameLine();
                ImGui::SetCursorScreenPos({p.x+width+ImGui::GetStyle().ItemSpacing.x,p.y});
                if (ui::button(remove,{ui::ButtonVariant::Toolbar,false,false,
                        label("Remove this choice and its connection.","移除此選項與連線。")}))
                    edit.apply("story.choice.edit",{{"node",edit.id},{"action","remove"},{"index",i},{"expected",choice}});
                edit.ui.observe("story.branch.remove."+number);
            });
            branch.row(label("Target","目標"),[&] {
                drawRoute(edit,graph,document.at("nodes"),choice,"choice."+number);
            });
        }
    }
    if (document.contains("hotspots")) {
        PropertyTable spots("story.hotspots");
        for (const auto& area : document.at("hotspots")) {
            if (area.contains("source") && area.at("source")!=edit.id) continue;
            const auto& id=area.at("id").get_ref<const std::string&>();
            ui::ScopedId item(id.c_str());
            spots.row(area.value("label",id).c_str(),[&] {
                drawRoute(edit,graph,document.at("nodes"),{{"next",area.value("node","")}},"hotspot."+id);
            });
        }
    }
    if (layered) layers.draw(edit,document,line);
}
} // namespace azurerender::story
