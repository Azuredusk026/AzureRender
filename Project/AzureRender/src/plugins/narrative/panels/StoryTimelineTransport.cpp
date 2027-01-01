#include "StoryControls.hpp"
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
    if (layered) addLayeredLanes(frame,snapshot.at("document"));
    if (const auto& catalog=sequence.graph()->catalog())
        addProjectLanes(frame.lanes,node,*catalog,session.context());
    const auto& lanes=frame.lanes;
    if (lanes.empty()) {
        state.lane.clear();
        state.selected=-1;
        state.selectedSeconds.reset();
    } else if (!frame.lane(state.lane)) {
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

void previewControls(const Frame& frame) {
    auto& state=frame.state;
    auto& sequence=frame.sequence;
    const auto& node=frame.line;
    const auto& id=frame.edit.id;
    const auto& nodes=sequence.nodes();
    const auto& sounds=frame.sounds;
    PropertyTable properties("story.preview");
    properties.row(label("Playback","播放控制"),[&] {
        if (ui::button(label("Rewind","回到開頭"),{ui::ButtonVariant::Default,false,false,
                       label("Return to the start of this line.","返回此句開頭。")})) {
            state.running=false;
            frame.seek(0);
        }
        frame.edit.ui.observe("story.timeline.rewind");
        ImGui::SameLine();
        if (ui::button(state.running ? label("Pause","暫停") : label("Preview","預覽"),
                       {ui::ButtonVariant::Default,false,false,
                        label("Preview or pause this line in the scene.","在場景中預覽或暫停這句對話。")})) {
            if (!state.running && state.time>=state.duration) frame.seek(0);
            state.running=!state.running;
            state.start=ImGui::GetTime()-state.time;
        }
        frame.edit.ui.observe("story.timeline.play");
        if (ImGui::GetContentRegionAvail().x>310*frame.edit.ui.dpi) ImGui::SameLine();
        ImGui::TextDisabled("%.3f / %.3f s",state.time,state.duration);
    });
    if (!sequence.layeredTools()) return;
    if (node.contains("actors") && !node.at("actors").empty()) properties.row(label("Actor","角色"),[&] {
        const auto& actors=node.at("actors");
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
        hint(label("Choose whose animation to edit.","選擇要編輯動畫的角色。"));
    });
    if (sounds.size()>1) properties.row(label("Audio Source","音訊來源"),[&] {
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
        hint(label("Choose a source for new audio keys.","選擇新音訊關鍵影格的來源。"));
    });
    if (node.contains("audio")) properties.row(label("Listen","試聽"),[&] {
        if (ImGui::Checkbox("##listen",&state.sound)) state.audition.reset();
        frame.edit.ui.observe("story.timeline.listen");
        hint(label("Play audio cues during the preview.","預覽時播放音訊提示。"));
    });
    if (node.contains("transitionEffect") && nodes.size()>1) properties.row(label("From Node","來源節點"),[&] {
        const auto line=std::find_if(nodes.begin(),nodes.end(),[&](const auto& item){ return item.id==id; });
        auto cursor = sequence.cursor();
        const auto previous = line == nodes.begin() ? std::string(story::label("No origin","無起點")) : std::prev(line)->id;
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
        hint(label("Preview the transition from this node.","從此節點預覽轉場。"));
    });
    if (!frame.lanes.empty()) properties.row(label("Keyframes","關鍵影格"),[] {
        ImGui::TextWrapped("%s",label("Drag to move. Double-click a track to add a key.",
                                     "拖曳即可移動。在軌道上按兩下以新增關鍵影格。"));
    });
}
} // namespace azurerender::story::timeline
