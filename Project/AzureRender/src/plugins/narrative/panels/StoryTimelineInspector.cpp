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
        if (ui::button("Edit key")) { state.original=state.draft=selected; open=true; }
        frame.edit.ui.observe("story.timeline.edit");
        ImGui::SameLine();
        if (ui::button("Delete")) {
            action = frame.request("remove");
            action.update({{"index", state.selected}, {"expected", selected}});
        }
        frame.edit.ui.observe("story.timeline.remove");
        ImGui::EndDisabled();
    };
    if (inspector > 0) {
        ImGui::SameLine(0, 8*dpi);
        ImGui::BeginGroup();
        ImGui::TextDisabled("KEYFRAME");
        if (state.selectedSeconds) {
            ImGui::Text("%s  /  %s",state.lane.c_str(),clockLabel(*state.selectedSeconds).c_str());
            ImGui::TextUnformatted(frame.lane(state.lane)->label(selected).c_str());
        } else {
            ImGui::TextUnformatted(state.lane.c_str());
            ImGui::TextDisabled("Select a diamond");
        }
        controls();
        if (frame.sequence.layeredTools() && H > 138*dpi && node.contains("audio")) {
            const auto active = story::activeCues(node, state.time);
            ImGui::TextDisabled("Audio  /  %zu active", active.size());
            if (clip && state.lane == "audio")
                ImGui::TextDisabled("Clip  /  %.3f s", clip->at("length").get<double>());
        }
        ImGui::EndGroup();
    } else controls();

    if (open) {
        state.heldRevision=frame.edit.revision;
        ImGui::OpenPopup("Edit key###storyKey");
    }
    ImGui::SetNextWindowSizeConstraints({288*dpi,0},{520*dpi,480*dpi});
    if (ImGui::BeginPopup("Edit key###storyKey")) {
        ImGui::Text("%s  /  %s", state.node.c_str(), state.lane.c_str());
        ImGui::Separator();
        if (state.heldRevision!=frame.edit.revision || state.original!=selected || !state.draft.is_object()) {
            ImGui::TextDisabled("Key changed. Select it again.");
            frame.edit.ui.observe("story.timeline.conflict");
        } else {
            ImGui::PushItemWidth(178*dpi);
            double time=state.draft.at("time");
            if (ImGui::InputDouble("Time (s)",&time,.01,.1,"%.3f"))
                state.draft["time"]=std::clamp(time,0.,86400.);
            frame.edit.ui.observe("story.timeline.property.time");
            const auto valid=frame.lane(state.lane)->edit(state.draft,
                [&](const std::string& name){ frame.edit.ui.observe("story.timeline.property."+name); });
            ImGui::PopItemWidth();
            if (ui::button("Apply", {ui::ButtonVariant::Primary,false,!valid})) {
                action = frame.request("set");
                action.update({{"index", state.selected}, {"key", state.draft}, {"expected", state.original}});
                ImGui::CloseCurrentPopup();
            }
            frame.edit.ui.observe("story.timeline.apply");
            ImGui::SameLine();
        }
        if (ui::button("Cancel")) ImGui::CloseCurrentPopup();
        frame.edit.ui.observe("story.timeline.cancel");
        ImGui::EndPopup();
    }
}

} // namespace azurerender::story::timeline
