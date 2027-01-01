#include "StoryControls.hpp"
#include "StoryTimelineFrame.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "ui/Widgets.hpp"

#include <algorithm>
#include <cstdio>

namespace azurerender::story::timeline {
namespace {
std::string clockLabel(double time) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.3f s", time);
    return buffer;
}
}

void inspect(const Frame& frame,GridSize area,Change& change) {
    auto& state=frame.state;
    auto& selected=change.selected;
    state.selectedSeconds.reset();
    if (selected.is_object()) state.selectedSeconds=selected.at("time").get<double>();
    auto& action=change.action;
    auto open=change.open;
    const auto& node=frame.line;
    const auto* lane=frame.lane(state.lane);
    if (!lane) return;
    const auto* clip=frame.clip;
    const auto dpi=frame.edit.ui.dpi;
    const auto [inspector,H]=area;
    const auto controls = [&] {
        const bool valid = selected.is_object();
        ImGui::BeginDisabled(!valid || state.drag);
        if (ui::button(story::label("Edit Key","編輯關鍵影格"))) { state.original=state.draft=selected; open=true; }
        frame.edit.ui.observe("story.timeline.edit");
        hint(valid ? label("Edit the selected keyframe.","編輯所選關鍵影格。") :
                     label("Select a keyframe to edit.","請選取要編輯的關鍵影格。"));
        ImGui::SameLine();
        if (ui::button(story::label("Delete","刪除"))) {
            action = frame.request("remove");
            action.update({{"index", state.selected}, {"expected", selected}});
        }
        frame.edit.ui.observe("story.timeline.remove");
        hint(valid ? label("Delete the selected keyframe.","刪除所選關鍵影格。") :
                     label("Select a keyframe to delete.","請選取要刪除的關鍵影格。"));
        ImGui::EndDisabled();
    };
    if (inspector > 0) {
        ImGui::SameLine(0, 8*dpi);
        ImGui::BeginGroup();
        ImGui::TextDisabled(story::label("Keyframe","關鍵影格"));
        if (state.selectedSeconds) {
            ImGui::Text("%s  /  %s",lane->title.c_str(),clockLabel(*state.selectedSeconds).c_str());
            ImGui::TextUnformatted(lane->label(selected).c_str());
        } else {
            ImGui::TextUnformatted(lane->title.c_str());
            ImGui::TextDisabled(story::label("Select a diamond","選取菱形標記"));
        }
        controls();
        if (frame.sequence.layeredTools() && H > 138*dpi && node.contains("audio")) {
            const auto active = story::activeCues(node, state.time);
            ImGui::TextDisabled(story::label("Audio  /  %zu active","音訊  /  %zu 個播放中"), active.size());
            if (clip && state.lane == "audio")
                ImGui::TextDisabled(story::label("Clip  /  %.3f s","片段  /  %.3f 秒"), clip->at("length").get<double>());
        }
        ImGui::EndGroup();
    } else controls();

    if (open) {
        state.heldRevision=frame.edit.revision;
        ImGui::OpenPopup(story::label("Edit key###storyKey","編輯關鍵影格###storyKey"));
    }
    ImGui::SetNextWindowSizeConstraints({348*dpi,0},{520*dpi,480*dpi});
    if (ImGui::BeginPopup(story::label("Edit key###storyKey","編輯關鍵影格###storyKey"))) {
        ImGui::Text("%s  /  %s", state.node.c_str(), lane->title.c_str());
        ImGui::Separator();
        if (state.heldRevision!=frame.edit.revision || state.original!=selected || !state.draft.is_object()) {
            ImGui::TextDisabled(story::label("Key changed. Select it again.","關鍵影格已變更，請重新選取。"));
            frame.edit.ui.observe("story.timeline.conflict");
        } else {
            {
                PropertyTable timing("timeline.key.time");
                timing.row(label("Time (s)","時間（秒）"),[&] {
                    double time=state.draft.at("time");
                    if (ImGui::InputDouble("##time",&time,.01,.1,"%.3f"))
                        state.draft["time"]=std::clamp(time,0.,86400.);
                    frame.edit.ui.observe("story.timeline.property.time");
                });
            }
            const auto valid=lane->edit(state.draft,
                [&](const std::string& name){ frame.edit.ui.observe("story.timeline.property."+name); });
            if (ui::button(story::label("Apply","套用"), {ui::ButtonVariant::Primary,false,!valid})) {
                action = frame.request("set");
                action.update({{"index", state.selected}, {"key", state.draft}, {"expected", state.original}});
                ImGui::CloseCurrentPopup();
            }
            frame.edit.ui.observe("story.timeline.apply");
            hint(valid ? label("Apply the keyframe changes.","套用關鍵影格變更。") :
                         label("Correct the highlighted fields.","請修正標示的欄位。"));
            ImGui::SameLine();
        }
        if (ui::button(story::label("Cancel","取消"))) ImGui::CloseCurrentPopup();
        frame.edit.ui.observe("story.timeline.cancel");
        hint(label("Discard changes to this keyframe.","捨棄此關鍵影格的變更。"));
        ImGui::EndPopup();
    }
}

} // namespace azurerender::story::timeline
