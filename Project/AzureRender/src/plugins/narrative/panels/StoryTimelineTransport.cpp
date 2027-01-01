#include "StoryLabels.hpp"
#include "StoryTimelineFrame.hpp"
#include "plugins/narrative/authoring/TimelineAudition.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Widgets.hpp"

#include <algorithm>
#include <iterator>

namespace azurerender::story::timeline {
bool transport(Frame& frame,Json& snapshot) {
    auto& state=frame.state;
    auto& session=frame.edit.session;
    auto& sequence=frame.sequence;
    const auto& id=frame.edit.id;
    const auto& node=frame.line;
    const auto dpi=frame.edit.ui.dpi;
    const auto& nodes = sequence.nodes();
    const auto line = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n.id == id; });
    if (line == nodes.end()) return false;
    const Json empty=Json::array();
    const bool layered = sequence.layeredTools();
    const auto& actors = layered && node.contains("actors") ? node.at("actors") : empty;
    auto& sounds=frame.sounds;
    if (layered) {
        for (const auto& entity : session.context().scene().nodes)
            if (session.context().componentData(entity.id, "azure.audio-source").is_object())
                sounds.push_back(entity.id);
    }
    if (state.node != id) {
        state = {};
        state.node = id;
        state.time = sequence.cursor().seconds;
        if (!actors.empty()) state.actor = actors[0].at("actor").get<std::string>();
        if (layered && node.contains("audio") && !node.at("audio").empty()) state.audio = node.at("audio").front().at("entity").get<std::string>();
        else if (!sounds.empty()) state.audio = sounds.front();
    }
    if (!state.drag) state.duration = std::max(.1, line->duration);
    if (state.running && (sequence.cursor().id != id || sequence.cursor().seconds != state.time))
        state.running = false;
    if (!state.drag && !state.scrubbing && !state.running) state.time = sequence.cursor().seconds;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x > 302 * dpi && !actors.empty()) {
        ImGui::SetNextItemWidth(100 * dpi);
        if (ImGui::BeginCombo("##timelineActor", state.actor.c_str())) {
            for (const auto& a : actors) {
                const auto name = a.at("actor").get<std::string>();
                if (ImGui::Selectable(name.c_str(), state.actor == name)) {
                    state.actor = name;
                    state.selected = -1;
                }
            }
            ImGui::EndCombo();
        }
        frame.edit.ui.observe("story.timeline.actor");
        ImGui::SameLine();
    }
    if (ui::button("|<")) { state.running = false; frame.seek(0); }
    frame.edit.ui.observe("story.timeline.rewind");
    ImGui::SameLine();
    if (ui::button(state.running ? story::label("Pause","暫停") : story::label("Preview","預覽"))) {
        if (!state.running && state.time >= state.duration) frame.seek(0);
        state.running = !state.running;
        state.start = ImGui::GetTime() - state.time;
    }
    frame.edit.ui.observe("story.timeline.play");
    if (layered && node.contains("audio") && ImGui::GetContentRegionAvail().x > 320*dpi) {
        ImGui::SameLine();
        if (ImGui::Checkbox(story::label("Listen","試聽"), &state.sound)) state.audition.reset();
        frame.edit.ui.observe("story.timeline.listen");
    }
    if (state.running) {
        const auto elapsed = ImGui::GetTime() - state.start;
        frame.seek(std::min(state.duration, elapsed));
        if (layered && state.sound && node.contains("audio")) {
            try {
                if (!state.audition)
                    state.audition = std::make_shared<story::TimelineAudition>(session.context(), node);
                state.cueStarts += state.audition->present(state.time);
            } catch (const std::exception& error) {
                frame.edit.error = error.what();
                state.sound = false;
                state.audition.reset();
            }
        }
        if (elapsed >= state.duration) state.running = false;
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%.3f / %.3f s", state.time, state.duration);
    const auto remaining = [] {
        return ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - ImGui::GetItemRectMax().x;
    };
    if (sounds.size() > 1) {
        if (remaining() > 208*dpi) ImGui::SameLine();
        ImGui::TextDisabled(story::label("Audio","音訊"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(128*dpi);
        if (ImGui::BeginCombo("##cueSource", state.audio.c_str())) {
            for (const auto& sound : sounds) {
                if (ImGui::Selectable(sound.c_str(), sound == state.audio)) {
                    state.audio = sound;
                    if (state.lane == "audio") state.selected = -1;
                }
                frame.edit.ui.observe("story.timeline.source." + sound);
            }
            ImGui::EndCombo();
        }
        frame.edit.ui.observe("story.timeline.source");
    }
    if (layered && node.contains("transitionEffect") && nodes.size() > 1 && remaining() > 190*dpi) {
        ImGui::SameLine();
        ImGui::TextDisabled(story::label("From","起點"));
        ImGui::SameLine();
        auto cursor = sequence.cursor();
        const auto previous = line == nodes.begin() ? std::string(story::label("No origin","無起點")) : std::prev(line)->id;
        ImGui::SetNextItemWidth(120*dpi);
        if (ImGui::BeginCombo("##timelineBranch", cursor.origin.empty() ? previous.c_str() : cursor.origin.c_str())) {
            for (const auto& source : nodes) {
                if (source.id == id) continue;
                if (ImGui::Selectable(source.id.c_str(), (cursor.origin.empty() ? previous : cursor.origin) == source.id)) {
                    cursor.origin = source.id;
                    cursor.originTime = -1;
                    cursor.mode.clear();
                    cursor.rule.clear();
                    sequence.seek(cursor);
                    state.running = false;
                }
                frame.edit.ui.observe("story.timeline.from." + source.id);
            }
            ImGui::EndCombo();
        }
        frame.edit.ui.observe("story.timeline.from");
    }
    if (remaining() > 235*dpi) {
        ImGui::SameLine();
        ImGui::TextDisabled(story::label("Drag keys   /   Double-click to add","拖曳關鍵影格，按兩下即可新增"));
    }

    if (layered) addLayeredLanes(frame,snapshot.at("document"));
    addProjectLanes(frame.lanes,node,*sequence.graph()->catalog(),frame.edit.session.context());
    const auto& lanes=frame.lanes;
    if (lanes.empty()) {
        ImGui::TextDisabled(story::label("Declare timeline commands to add tracks.","請先設定時間軸指令，再新增軌道。"));
        return false;
    }
    if (!frame.lane(state.lane)) {
        state.lane=lanes.front().name;
        state.selected=-1;
    }
    // Display-only cache next to the snapshot, never in the authored document.
    // A document refresh drops derived data. Scrubbing performs no file I/O.

    if (layered && !state.audio.empty() && node.contains("audio")) {
        auto& cache = snapshot["clips"];
        if (!cache.contains(state.audio)) {
            try { cache[state.audio] = story::timelineClip(session.context(), state.audio); }
            catch (const std::exception& error) { cache[state.audio] = nullptr; frame.edit.error = error.what(); }
        }
        if (cache.at(state.audio).is_object()) frame.clip = &cache.at(state.audio);
    }
    return true;
}
} // namespace azurerender::story::timeline
