#include "StoryTimelineFrame.hpp"
#include "StoryControls.hpp"
#include "editor/EditorSession.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace azurerender::story {
void TimelineState::stop() {
    preview.reset();
    audition.reset();
    running=drag=resize=scrubbing=false;
}

nlohmann::json TimelineState::observation() const {
    nlohmann::json report{{"node",node},{"running",running},{"seconds",time},{"lane",lane},
                          {"page",lanePage},{"audition",bool(audition)},{"audioStarts",cueStarts}};
    if (selectedSeconds) report["selectedSeconds"]=*selectedSeconds;
    return report;
}

namespace timeline {
void Frame::seek(double seconds) const {
    auto cursor = sequence.cursor();
    cursor.id = edit.id;
    cursor.seconds = std::clamp(seconds, 0., 86400.);
    cursor.mode.clear();
    cursor.rule.clear();
    sequence.seek(cursor);
    state.time = cursor.seconds;
}

double Frame::snap(double seconds) const {
    const auto bounded = std::clamp(seconds, 0., state.duration);
    return std::min(state.duration, std::round(bounded * 1000.) / 1000.);
}

const TimelineLane* Frame::lane(const std::string& name) const {
    const auto found=std::find_if(lanes.begin(),lanes.end(),[&](const auto& item){ return item.name==name; });
    return found==lanes.end() ? nullptr : &*found;
}

std::string Frame::actorFor(const std::string& name) const {
    const auto* item=lane(name);
    return item && item->style==TrackStyle::Actor ? state.actor : std::string{};
}

Json Frame::request(const std::string& verb) const {
    return {{"action",verb},{"node",edit.id},{"lane",state.lane},{"scope",actorFor(state.lane)}};
}

// A preview is always evaluated from the last published document. Only
// release may return a command. Cancellation removes the transient frame.
void moveKey(const Frame& frame,const Json& document,Change& change,double secondsPerPixel) {
    auto& state=frame.state;
    auto& sequence=frame.sequence;
    const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape) || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const float distance = ImGui::GetMousePos().x - static_cast<float>(state.mouseX);
    auto newTime = frame.snap(state.start + distance * secondsPerPixel);
    if (state.resize) newTime = std::max(state.original.at("time").get<double>() + .001, newTime);
    const bool moved = std::abs(distance) > 1 || state.requested >= 0;
    if (!cancel && moved && newTime != state.requested) {
        state.requested = newTime;
        auto key = state.original;
        if (state.resize) key["duration"] = newTime - key.at("time").get<double>();
        else key["time"] = newTime;
        auto trial = frame.request("set");
        trial.update({{"index", state.selected}, {"key", key}, {"expected", state.original}});
        try {
            auto candidate = document;
            auto& lines = candidate.at("nodes");
            auto found = std::find_if(lines.begin(), lines.end(), [&](const auto& item) { return item.at("id") == frame.edit.id; });
            if (found == lines.end()) throw std::invalid_argument("Story node changed during drag");
            story::editTimeline(*found, trial,sequence.graph()->projection().tracks());
            if (!state.preview)
                state.preview=std::make_shared<narrative::PreviewDraft>(frame.edit.session);
            state.preview->project(std::move(candidate),newTime);
            state.draft = std::move(key);
            state.time = newTime;
            frame.edit.error.clear();
        } catch (const std::exception& error) { frame.edit.error = error.what(); }
    }
    if (cancel || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const bool sampled=state.preview && state.preview->current();
        state.preview.reset();
        if (!cancel && moved && sampled && frame.edit.error.empty() && state.draft != state.original) {
            change.resized = state.resize;
            change.action = frame.request("set");
            change.action.update({{"index", state.selected}, {"key", state.draft}, {"expected", state.original}});
        } else {
            frame.seek(state.start);
        }
        state.drag = state.resize = false;
    }
}

static void submit(const Frame& frame,const Change& change) {
    auto& state=frame.state;
    const auto& action=change.action;
    if (action.is_object()) state.running=false;
    if (!state.running) state.audition.reset();
    if (!action.is_object() || !frame.edit.apply("story.timeline.key",action)) return;
    state.selected=-1;
    const auto& sequence=frame.sequence;
    if (!action.contains("key") || !sequence.value()) return;
    const auto& graph=*sequence.graph();
    if (!graph.contains(frame.edit.id)) return;
    const auto keys=laneKeys(graph.node(frame.edit.id),state.lane,frame.actorFor(state.lane),graph.projection().tracks());
    const auto& key=action.at("key");
    if (frame.lane(state.lane)->style==TrackStyle::Audio) state.audio=key.at("entity").get<std::string>();
    for (std::size_t k=0;k<keys.size();++k)
        if (keys[k].at("time")==key.at("time") && keys[k].value("entity","")==key.value("entity","") &&
            keys[k].value("id","")==key.value("id","")) state.selected=static_cast<int>(k);
    if (!change.resized && action.at("action")=="set") frame.seek(key.at("time").get<double>());
}
} // namespace timeline

void drawTimeline(const NodeEdit& edit,TimelineState& state,nlohmann::json& snapshot,const nlohmann::json& node) {
    timeline::Frame frame{edit,state,narrative::sequence(edit.session),node,{},{}};
    if (state.drag && state.heldRevision!=edit.revision) {
        // A new revision has already replaced the sampled document. Discard
        // the pointer gesture without seeking or republishing its old copy.
        state.stop();
        state.selected=-1;
        edit.error="Timeline changed during drag. Select the key again.";
    }
    if (!timeline::transport(frame,snapshot)) return;
    timeline::Change change;
    // Standalone dialogue can have a duration without any authored tracks.
    // Keep the playhead usable even when no keyframe lane is registered.
    if (frame.lanes.empty()) {
        PropertyTable timing("story.line.timing");
        timing.row(label("Playhead","播放位置"),[&] {
            auto seconds=static_cast<float>(state.time);
            if (ImGui::SliderFloat("##seconds",&seconds,0,static_cast<float>(state.duration),"%.3f s")) {
                state.running=false;
                frame.seek(frame.snap(seconds));
            }
            edit.ui.observe("story.timeline.playhead");
            hint(label("Drag to preview this line at a specific time.","拖曳以預覽對話的指定時間。"));
        });
        if (node.contains("duration")) timing.row(label("Duration","持續時間"),[&] {
            auto duration=node.at("duration").get<float>();
            if (ImGui::DragFloat("##duration",&duration,.05F,0.F,86400.F,"%.2f s",ImGuiSliderFlags_AlwaysClamp)) {
                state.stop();
                edit.patch("duration",duration,"story.duration");
            }
            edit.ui.observe("story.timeline.duration");
            if (ImGui::IsItemDeactivatedAfterEdit()) edit.session.edit("history.end-edit");
        });
    } else {
        const auto grid=timeline::drawGrid(frame,snapshot.at("document"),change);
        timeline::inspect(frame,grid,change);
    }
    if (edit.revision) timeline::previewControls(frame);
    timeline::submit(frame,change);
}
} // namespace azurerender::story
