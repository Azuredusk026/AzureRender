#include "StoryLabels.hpp"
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
    const auto* clip=frame.clip;
    const auto dpi=frame.edit.ui.dpi;
    const auto [inspector,H]=area;
    const auto controls = [&] {
        const bool valid = selected.is_object();
        ImGui::BeginDisabled(!valid || state.drag);
        if (ui::button(story::label("Edit key","編輯關鍵影格"))) { state.original=state.draft=selected; open=true; }
        frame.edit.ui.observe("story.timeline.edit");
        ImGui::SameLine();
        if (ui::button(story::label("Delete","刪除"))) {
            action = frame.request("remove");
            action.update({{"index", state.selected}, {"expected", selected}});
        }
        frame.edit.ui.observe("story.timeline.remove");
        ImGui::EndDisabled();
    };
    if (inspector > 0) {
        ImGui::SameLine(0, 8*dpi);
        ImGui::BeginGroup();
        ImGui::TextDisabled(story::label("Keyframe","關鍵影格"));
        if (state.selectedSeconds) {
            ImGui::Text("%s  /  %s",state.lane.c_str(),clockLabel(*state.selectedSeconds).c_str());
            ImGui::TextUnformatted(frame.lane(state.lane)->label(selected).c_str());
        } else {
            ImGui::TextUnformatted(state.lane.c_str());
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
    ImGui::SetNextWindowSizeConstraints({288*dpi,0},{520*dpi,480*dpi});
    if (ImGui::BeginPopup(story::label("Edit key###storyKey","編輯關鍵影格###storyKey"))) {
        ImGui::Text("%s  /  %s", state.node.c_str(), state.lane.c_str());
        ImGui::Separator();
        if (state.heldRevision!=frame.edit.revision || state.original!=selected || !state.draft.is_object()) {
            ImGui::TextDisabled(story::label("Key changed. Select it again.","關鍵影格已變更，請重新選取。"));
            frame.edit.ui.observe("story.timeline.conflict");
        } else {
            ImGui::PushItemWidth(178*dpi);
            double time=state.draft.at("time");
            if (ImGui::InputDouble(story::label("Time (s)","時間（秒）"),&time,.01,.1,"%.3f"))
                state.draft["time"]=std::clamp(time,0.,86400.);
            frame.edit.ui.observe("story.timeline.property.time");
            const auto valid=frame.lane(state.lane)->edit(state.draft,
                [&](const std::string& name){ frame.edit.ui.observe("story.timeline.property."+name); });
            ImGui::PopItemWidth();
            if (ui::button(story::label("Apply","套用"), {ui::ButtonVariant::Primary,false,!valid})) {
                action = frame.request("set");
                action.update({{"index", state.selected}, {"key", state.draft}, {"expected", state.original}});
                ImGui::CloseCurrentPopup();
            }
            frame.edit.ui.observe("story.timeline.apply");
            ImGui::SameLine();
        }
        if (ui::button(story::label("Cancel","取消"))) ImGui::CloseCurrentPopup();
        frame.edit.ui.observe("story.timeline.cancel");
        ImGui::EndPopup();
    }
}

} // namespace azurerender::story::timeline
