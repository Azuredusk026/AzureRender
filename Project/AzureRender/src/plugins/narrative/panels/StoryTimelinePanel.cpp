#include "plugins/narrative/panels/NarrativeWorkspace.hpp"

#include "plugins/narrative/authoring/StoryTimeline.hpp"
#include "plugins/narrative/authoring/TimelineAudition.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace azurerender {
namespace {
using Json = nlohmann::json;
struct Lane {
    const char* name;
    const char* title;
    ImU32 color;
};
constexpr Lane lanes[] = {
    {"camera", "Camera", IM_COL32(103, 172, 255, 255)},
    {"pose", "Pose", IM_COL32(178, 149, 255, 255)},
    {"expression", "Expression", IM_COL32(246, 143, 199, 255)},
    {"transition", "Transition", IM_COL32(255, 175, 86, 255)},
    {"audio", "Audio", IM_COL32(242, 204, 108, 255)}
};

std::string clockLabel(double time) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.3f s", time);
    return buffer;
}

std::string keyLabel(const std::string& lane, const Json& key) {
    if (lane == "audio") return key.value("channel","se")+" / "+key.at("entity").get<std::string>();
    if (lane == "transition") return key.at("kind");
    if (lane == "expression") return key.at("expression");
    const auto& xy = key.at("offset");
    return std::to_string(std::lround(xy.at(0).get<double>())) + ", " +
           std::to_string(std::lround(xy.at(1).get<double>()));
}

std::string actorFor(const std::string& lane, const std::string& actor) {
    return lane == "pose" || lane == "expression" ? actor : "";
}

void drawEnvelope(ImDrawList& draw, const Json& clip, double elapsed, double span,
                  float left, float right, float center, float height, ImU32 color) {
    if (right <= left || span <= 0 || !clip.contains("peaks")) return;
    const auto& peaks = clip.at("peaks");
    const double length = clip.at("length");
    const double offset = clip.at("offset");
    const bool loop = clip.at("loop");
    const double count = static_cast<double>(peaks.size());
    const auto bins = static_cast<std::size_t>(std::min(count, std::ceil(span * count / ((right-left) * length))));
    // Pick the loudest bin in each screen column. A short impulse must
    // remain visible even when the whole line fits in a few hundred pixels.
    for (float x = left; x < right; x += 1.F) {
        const double t = elapsed + offset + (x-left) * span / (right-left);
        const auto a = static_cast<std::size_t>((loop ? std::fmod(t, length) : t) * count / length);
        float peak = 0;
        for (std::size_t i = 0; i < bins && (loop || a+i < peaks.size()); ++i)
            peak = std::max(peak, peaks[(a+i) % peaks.size()].get<float>());
        const auto radius = height * std::min(1.F, std::sqrt(peak));
        draw.AddLine({x, center-radius}, {x, center+radius}, color);
    }
}

Json defaultKey(const Json& doc, const Json& node, const LayeredSequencePreview& sequence, double seconds,
                const std::string& lane, const std::string& actor, const std::string& audio) {
    Json key = {{"time", seconds}};
    if (lane == "transition") {
        key.update({{"kind", "dissolve"}, {"duration", .4}, {"amount", 1.}, {"softness", .06}});
    } else if (lane == "audio") {
        if (audio.empty()) throw std::invalid_argument("Add an audio source to the scene first");
        key.update({{"entity", audio}, {"volume", .8}, {"fadeSeconds", .02}});
    } else {
        // Sample the authored line. A composited incoming transition would feed
        // the old actor's offset back into the new key on every insertion.
        const auto rows = story::StoryDocument(doc, *sequence.scene()).sample(node.at("id"), seconds);
        if (lane == "camera") {
            key["offset"] = {0, 0};
            for (const auto& row : rows) if (row[0] == "camera") key["offset"] = {row[1], row[2]};
            key["ease"] = "smooth";
        } else {
            if (actor.empty()) throw std::invalid_argument("Place an actor on this line first");
            key["actor"] = actor;
            if (lane == "pose") {
                const auto& layer = doc.at("cast").at(actor).at("layers").at(0);
                for (const auto& row : rows) {
                    if (row[0] != "pose" || row[1] != layer) continue;
                    key["offset"] = {row[2], row[3]};
                    key["opacity"] = row[4];
                    key["scale"] = row[5];
                    key["ease"] = "smooth";
                }
            } else {
                for (const auto& place : node.at("actors"))
                    if (place.at("actor") == actor) key["expression"] = place.at("expression");
                for (const auto& held : story::laneKeys(node, lane, actor))
                    if (held.at("time") <= seconds) key["expression"] = held.at("expression");
            }
        }
    }
    return key;
}

template<class Observe>
void editValues(const std::string& lane, Json& draft, const Json& doc, const std::vector<std::string>& sounds,
                const Layered2DScene& scene, const Observe& observe) {
    const auto scalar = [&](const char* field, const char* label, double fallback, double low, double high) {
        double v = draft.value(field, fallback);
        if (ImGui::InputDouble(label, &v, .01, .1, "%.3f")) draft[field] = std::clamp(v, low, high);
        observe(field);
    };
    const auto combo = [&](const char* field, const char* label, const std::vector<std::string>& choices) {
        const auto value = draft.value(field, std::string(field)=="channel" ? "se" : "");
        if (ImGui::BeginCombo(label, value.c_str())) {
            for (const auto& option : choices) {
                if (ImGui::Selectable(option.c_str(), option == value)) draft[field] = option;
                observe(std::string(field) + "." + option);
            }
            ImGui::EndCombo();
        }
        observe(field);
    };
    ImGui::PushItemWidth(178);
    scalar("time", "Time (s)", 0, 0, 86400);
    if (lane == "camera" || lane == "pose") {
        for (int i = 0; i < 2; ++i) {
            double v = draft["offset"][i];
            if (ImGui::InputDouble(i ? "Y" : "X", &v, 1, 10, "%.2f"))
                draft["offset"][i] = std::clamp(v, -100000., 100000.);
            observe(i ? "y" : "x");
        }
        if (lane == "pose") {
            scalar("scale", "Scale", 1, .01, 100);
            scalar("opacity", "Opacity", 1, 0, 1);
        }
        combo("ease", "Ease in", {"linear", "smooth", "hold"});
    } else if (lane == "expression") {
        std::vector<std::string> names;
        for (const auto& item : doc.at("cast").at(draft.at("actor").get<std::string>()).at("expressions").items())
            names.push_back(item.key());
        combo("expression", "Expression", names);
    } else if (lane == "transition") {
        std::vector<std::string> modes;
        for (auto name : Layered2DTransition::names)
            if (name != "wipe" || !scene.rules.empty()) modes.emplace_back(name);
        combo("kind", "Effect", modes);
        scalar("duration", "Duration", .4, .001, 86400);
        scalar("amount", "Amount", 1, 0, 1);
        if (draft.at("kind") == "wipe" && !scene.rules.empty()) {
            if (draft.value("rule", "").empty()) draft["rule"] = scene.rules.front();
            combo("rule", "Rule map", scene.rules);
            scalar("softness", "Softness", .06, .001, .5);
        } else draft.erase("rule");
    } else {
        combo("entity", "Audio source", sounds);
        combo("channel", "Mix channel", {"voice","se","bgm"});
        bool timed=draft.contains("duration");
        if (ImGui::Checkbox("Limit duration",&timed)) {
            if (timed) draft["duration"]=1.;
            else draft.erase("duration");
        }
        observe("limited");
        if (timed) scalar("duration", "Duration (s)", 1, .001, 86400);
        scalar("volume", "Volume", 1, 0, 1);
        scalar("fadeSeconds", "Fade (s)", 0, 0, 10);
    }
    ImGui::PopItemWidth();
}
} // namespace

void NarrativeWorkspace::drawStoryTimeline(const Json& document, const Json& node) {
    auto& session = *session_;
    auto& sequence = narrative::sequence(session);
    auto& state = storyTimeline_;
    const auto& id = storyDraftNode_;
    const auto& nodes = sequence.nodes();
    const auto line = std::find_if(nodes.begin(), nodes.end(), [&](const auto& n) { return n.id == id; });
    if (line == nodes.end()) return;
    const auto actors = node.value("actors", Json::array());
    std::vector<std::string> sounds;
    for (const auto& entity : session.context().scene().nodes)
        if (session.context().componentData(entity.id, "azure.audio-source").is_object()) sounds.push_back(entity.id);
    if (state.node != id) {
        state = {};
        state.node = id;
        state.lane = "camera";
        state.time = sequence.cursor().seconds;
        if (!actors.empty()) state.actor = actors[0].at("actor").get<std::string>();
        if (node.contains("audio") && !node.at("audio").empty()) state.audio = node.at("audio").front().at("entity").get<std::string>();
        else if (!sounds.empty()) state.audio = sounds.front();
    }
    if (!state.drag) state.duration = std::max(.1, line->duration);
    if (state.running && (sequence.cursor().id != id || sequence.cursor().seconds != state.time))
        state.running = false;
    const auto seek = [&](double seconds) {
        auto cursor = sequence.cursor();
        cursor.id = id;
        cursor.seconds = std::clamp(seconds, 0., 86400.);
        cursor.mode.clear();
        cursor.rule.clear();
        sequence.seek(cursor);
        state.time = cursor.seconds;
    };
    if (!state.drag && !state.scrubbing && !state.running) state.time = sequence.cursor().seconds;
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x > 302 * dpi_ && !actors.empty()) {
        ImGui::SetNextItemWidth(100 * dpi_);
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
        observeWidget("story.timeline.actor");
        ImGui::SameLine();
    }
    if (ui::button("|<")) { state.running = false; seek(0); }
    observeWidget("story.timeline.rewind");
    ImGui::SameLine();
    if (ui::button(state.running ? "Pause" : "Preview")) {
        if (!state.running && state.time >= state.duration) seek(0);
        state.running = !state.running;
        state.start = ImGui::GetTime() - state.time;
    }
    observeWidget("story.timeline.play");
    if (node.contains("audio") && ImGui::GetContentRegionAvail().x > 320*dpi_) {
        ImGui::SameLine();
        if (ImGui::Checkbox("Listen", &state.sound)) state.audition.reset();
        observeWidget("story.timeline.listen");
    }
    if (state.running) {
        const auto elapsed = ImGui::GetTime() - state.start;
        seek(std::min(state.duration, elapsed));
        if (state.sound && node.contains("audio")) {
            try {
                if (!state.audition)
                    state.audition = std::make_shared<story::TimelineAudition>(session.context(), node);
                state.cueStarts += state.audition->present(state.time);
            } catch (const std::exception& error) {
                storyError_ = error.what();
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
        if (remaining() > 208*dpi_) ImGui::SameLine();
        ImGui::TextDisabled("Audio");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(128*dpi_);
        if (ImGui::BeginCombo("##cueSource", state.audio.c_str())) {
            for (const auto& sound : sounds) {
                if (ImGui::Selectable(sound.c_str(), sound == state.audio)) {
                    state.audio = sound;
                    if (state.lane == "audio") state.selected = -1;
                }
                observeWidget("story.timeline.source." + sound);
            }
            ImGui::EndCombo();
        }
        observeWidget("story.timeline.source");
    }
    if (node.contains("transitionEffect") && nodes.size() > 1 && remaining() > 190*dpi_) {
        ImGui::SameLine();
        ImGui::TextDisabled("From");
        ImGui::SameLine();
        auto cursor = sequence.cursor();
        const auto previous = line == nodes.begin() ? std::string("No origin") : std::prev(line)->id;
        ImGui::SetNextItemWidth(120*dpi_);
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
                observeWidget("story.timeline.from." + source.id);
            }
            ImGui::EndCombo();
        }
        observeWidget("story.timeline.from");
    }
    if (remaining() > 235*dpi_) {
        ImGui::SameLine();
        ImGui::TextDisabled("Drag keys   /   Double-click to add");
    }

    // Display-only cache next to the snapshot, never in the authored document.
    // A document refresh drops derived data. Scrubbing performs no file I/O.
    const Json* clip = nullptr;
    if (!state.audio.empty() && node.contains("audio")) {
        auto& cache = storySnapshot_["clips"];
        if (!cache.contains(state.audio)) {
            try { cache[state.audio] = story::timelineClip(session.context(), state.audio); }
            catch (const std::exception& error) { cache[state.audio] = nullptr; storyError_ = error.what(); }
        }
        if (cache.at(state.audio).is_object()) clip = &cache.at(state.audio);
    }
    // One capture surface for the complete grid keeps a drag alive when the
    // pointer crosses a lane boundary or leaves the window.
    const float W = std::max(362.F * dpi_, ImGui::GetContentRegionAvail().x);
    const float H = std::clamp(ImGui::GetContentRegionAvail().y - 2 * dpi_, 122 * dpi_, 280 * dpi_);
    const float inspector = W > 636 * dpi_ ? std::min(210 * dpi_, W * .23F) : 0.F;
    const auto origin = ImGui::GetCursorScreenPos();
    const float x = origin.x, y = origin.y, w = W - inspector, row = H / 6;
    const float label = 126 * dpi_, left = x + label + 10 * dpi_, right = x + w - 14 * dpi_;
    const auto xx = [&](double seconds) { return left + float(seconds / state.duration) * (right - left); };
    const auto snap = [&](double seconds) {
        const auto bounded = std::clamp(seconds, 0., state.duration);
        return std::min(state.duration, std::round(bounded * 1000.) / 1000.);
    };
    ImGui::InvisibleButton("##storyTimeGrid", {w, H});
    auto* draw = ImGui::GetWindowDrawList();
    const auto mouse = ImGui::GetMousePos();
    const bool hover = ImGui::IsItemHovered();
    const bool down = hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const bool twice = down && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    const float center = .5F * ImGui::GetFontSize();
    const auto hit = [&](float cx, float cy, float dx, float dy) {
        return hover && std::abs(mouse.x - cx) <= dx && std::abs(mouse.y - cy) <= dy;
    };
    draw->PushClipRect(origin, {x+w, y+H}, true);
    draw->AddRectFilled(origin, {x+w, y+H}, IM_COL32(26, 29, 37, 255), 4);
    draw->AddText({x+9*dpi_, y+row*.5F-center}, IM_COL32(167, 176, 195, 255), "TRACKS");
    const float plus = x + label - 12 * dpi_;
    for (int i = 0; i < 5; ++i) {
        const float top = y + (i+1)*row;
        if ((i&1) == 0) draw->AddRectFilled({x,top}, {x+w,top+row}, IM_COL32(34, 38, 48, 255));
        if (state.lane == lanes[i].name)
            draw->AddRectFilled({x,top}, {x+label,top+row}, IM_COL32(57, 65, 82, 255));
        draw->AddLine({x,top},{x+w,top}, IM_COL32(53, 58, 71, 255));
    }
    const int marks = std::clamp(int((right-left)/(62*dpi_)), 2, 10);
    for (int i = 0; i <= 5 * marks; ++i) {
        const double t = state.duration * i / (5 * marks);
        const float px = xx(t);
        const bool major = i % 5 == 0;
        draw->AddLine({px, y+row*(major?.79F:.90F)}, {px, y+(major?H:row)},
                      IM_COL32(85, 93, 112, major ? 130 : 180));
        if (major) {
            char stamp[32];
            std::snprintf(stamp, sizeof(stamp), "%.2f", t);
            draw->AddText({px-ImGui::CalcTextSize(stamp).x*.5F, y+row*.44F-center},
                          IM_COL32(190, 199, 219, 255), stamp);
        }
    }
    observeWidget("story.timeline.ruler", {left, y, right-left, row});
    bool consumed = false, open = false, resized = false;
    Json selected, action;
    const auto request = [&](const std::string& verb) {
        return Json{{"action", verb}, {"node", id}, {"lane", state.lane},
                    {"actor", actorFor(state.lane, state.actor)}};
    };
    const auto beginAdd = [&](const std::string& name) {
        state.running = false;
        // An earlier row may already have supplied this frame's inspector
        // value. Invalidate it together with the persisted selection.
        selected = nullptr;
        state.selected = -1;
        state.lane = name;
        try {
            action = request("add");
            action["key"] = defaultKey(document, node, sequence, state.time, name, state.actor, state.audio);
        } catch (const std::exception& error) {
            storyError_ = error.what();
            action = nullptr;
        }
    };
    // Consume the current pointer sample before drawing any lane. This keeps
    // the cursor, draft and scene in sync even during continuous motion.
    if (state.drag) {
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape) || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        const float distance = mouse.x - static_cast<float>(state.mouseX);
        auto newTime = snap(state.start + distance * state.duration / (right - left));
        if (state.resize) newTime = std::max(state.original.at("time").get<double>() + .001, newTime);
        const bool moved = std::abs(distance) > 1 || state.requested >= 0;
        if (!cancel && moved && newTime != state.requested) {
            state.requested = newTime;
            auto key = state.original;
            if (state.resize) key["duration"] = newTime - key.at("time").get<double>();
            else key["time"] = newTime;
            auto trial = request("set");
            trial.update({{"index", state.selected}, {"key", key}, {"expected", state.original}});
            try {
                auto candidate = document;
                auto& lines = candidate.at("nodes");
                auto found = std::find_if(lines.begin(), lines.end(), [&](const auto& item) { return item.at("id") == id; });
                if (found == lines.end()) throw std::invalid_argument("Story node changed during drag");
                story::editTimeline(*found, trial);
                sequence.reload(std::move(candidate));
                state.preview = true;
                state.draft = std::move(key);
                seek(newTime);
                storyError_.clear();
            } catch (const std::exception& error) { storyError_ = error.what(); }
        }
        if (cancel || !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            if (state.preview) sequence.reload(document);
            if (!cancel && moved && state.preview && storyError_.empty() && state.draft != state.original) {
                resized = state.resize;
                action = request("set");
                action.update({{"index", state.selected}, {"key", state.draft}, {"expected", state.original}});
            } else {
                seek(state.start);
            }
            state.preview = state.drag = state.resize = false;
        }
    }
    const bool showDraft = state.drag || (action.is_object() && action.contains("key"));
    for (int i = 0; i < 5; ++i) {
        const auto& lane = lanes[i];
        const std::string name = lane.name, tag = "story.timeline." + name;
        const auto color = lane.color;
        const float cy = y + (i + 1.5F) * row;
        draw->AddRectFilled({x,cy-.36F*row}, {x+3*dpi_,cy+.36F*row}, color, 1);
        draw->AddText({x+9*dpi_,cy-center}, IM_COL32(230, 232, 241, 255), lane.title);
        Json keys;
        try { keys = story::laneKeys(node, name, actorFor(name, state.actor)); }
        catch (const std::exception& error) { storyError_ = error.what(); continue; }
        const bool addable = name == "transition" ? keys.empty() : name == "audio" ? !sounds.empty() :
                             name == "camera" || !state.actor.empty();
        const bool addHover = hit(plus, cy, 10*dpi_, .44F*row);
        if (addable) {
            observeWidget(tag + ".add", {plus-9*dpi_, cy-8*dpi_, 18*dpi_,16*dpi_});
            draw->AddCircleFilled({plus,cy}, 7*dpi_, addHover ? color : IM_COL32(83, 91, 110, 230));
            draw->AddLine({plus-4*dpi_,cy},{plus+4*dpi_,cy},IM_COL32_WHITE,1.5F);
            draw->AddLine({plus,cy-4*dpi_},{plus,cy+4*dpi_},IM_COL32_WHITE,1.5F);
            if (addHover) {
                ImGui::SetTooltip("Add %s key at %.3f s", name.c_str(), state.time);
                if (down) { beginAdd(name); consumed = true; }
            }
        }
        observeWidget(tag + ".lane", {left,cy-row*.44F,right-left,row*.88F});
        // The handle and both adjacent spans use the same live draft. Sort
        // display indices only, so crossing a neighbour preserves edit IDs.
        std::vector<std::size_t> visible;
        for (std::size_t k = 0; k < keys.size(); ++k)
            if (name != "audio" || sounds.size() < 2 || keys[k].at("entity") == state.audio) visible.push_back(k);
        if (showDraft && state.lane == name && state.selected >= 0 &&
            static_cast<std::size_t>(state.selected) < keys.size()) {
            keys[static_cast<std::size_t>(state.selected)] = state.draft;
            std::stable_sort(visible.begin(), visible.end(), [&](auto a, auto b) {
                return keys[a].at("time") < keys[b].at("time");
            });
        }
        double clipStart = 0, clipStop = -1;
        bool previousBounded=false;
        for (std::size_t v = 0; v < visible.size(); ++v) {
            const auto k = visible[v];
            const bool chosen = state.lane == name && state.selected == static_cast<int>(k);
            const auto& key = keys[k];
            const double at = key.at("time");
            const float px = xx(at);
            double end = v + 1 < visible.size() ? keys[visible[v+1]].at("time").get<double>() : state.duration;
            if (name == "transition") end = at + key.at("duration").get<double>();
            if (name == "audio") {
                const bool bounded=key.contains("duration");
                if (at>=clipStop || at<clipStart || bounded || previousBounded || key.value("channel","")=="voice") {
                    clipStart=at;
                    clipStop=(!clip || clip->at("loop").get<bool>()) ? state.duration :
                        at + clip->at("length").get<double>() - clip->at("offset").get<double>();
                }
                previousBounded=bounded;
                end=std::min(end,bounded ? at+key.at("duration").get<double>() : clipStop);
            }
            const float tail = xx(std::min(end, state.duration));
            const float radius = std::min(6*dpi_, .29F*row);
            const auto target = tag + "." + std::to_string(k);
            observeWidget(target, {px-7*dpi_,cy-7*dpi_,14*dpi_,14*dpi_});
            const bool hot = hit(px,cy,7*dpi_,row*.42F);
            // A neighbouring key owns its diamond. Never give the edge
            // hit area priority over the next key's move gesture.
            const bool audioEdge=name=="audio" && tail>px+14*dpi_ &&
                (v+1==visible.size() || tail+14*dpi_<xx(keys[visible[v+1]].at("time").get<double>()));
            const bool resize = (name == "transition" || audioEdge) && !hot && hit(tail,cy,7*dpi_,row*.42F);
            if (tail > px+2) {
                const auto height = std::min(.36F * row, 12*dpi_);
                draw->AddRectFilled({px,cy-height},{tail,cy+height}, (color & ~IM_COL32_A_MASK) |
                    (ImU32(chosen ? 108 : 65) << IM_COL32_A_SHIFT), 2);
                if (name == "transition" || audioEdge) {
                    observeWidget((audioEdge ? target : tag) + ".end", {tail-6*dpi_,cy-7*dpi_,12*dpi_,14*dpi_});
                    draw->AddRectFilled({tail-2*dpi_,cy-height},{tail+2*dpi_,cy+height}, resize ? IM_COL32_WHITE : color);
                }
                const auto title = keyLabel(name, key);
                if (name == "audio" && clip && clip->contains("peaks")) {
                    const float inset = std::min(radius, (tail-px)*.2F);
                    const double skip = inset * (end-at) / (tail-px);
                    drawEnvelope(*draw, *clip, at-clipStart+skip, end-at-skip, px+inset, tail, cy, height, color);
                } else if (tail-px > ImGui::CalcTextSize(title.c_str()).x+22*dpi_)
                    draw->AddText({px+11*dpi_,cy-center}, IM_COL32(226, 232, 245, 255), title.c_str());
            }
            const auto diamond = [&](float r, ImU32 tint) {
                draw->AddQuadFilled({px,cy-r},{px+r,cy},{px,cy+r},{px-r,cy},tint);
            };
            if (chosen || hot) diamond(radius+2*dpi_, IM_COL32_WHITE);
            diamond(radius,color);
            if (chosen) selected = key;
            if ((hot || resize) && !state.drag) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                if (resize) ImGui::SetTooltip("End  %.3f s   /   Duration  %.3f s",end,end-at);
                else ImGui::SetTooltip("%s   %.3f s   %s", lane.title, at, keyLabel(name, key).c_str());
                if (down && !consumed) {
                    consumed = true;
                    state.running = false;
                    state.lane = name;
                    state.selected = static_cast<int>(k);
                    state.original = selected = state.draft = key;
                    state.drag = !twice;
                    state.resize = resize;
                    state.mouseX = mouse.x;
                    state.start = resize ? end : at;
                    state.requested = -1;
                    seek(state.start);
                    open = twice;
                }
            }
        }
        if (down && !consumed && hit((left+right)/2, cy, (right-left)/2, .47F*row)) {
            state.lane = name;
            state.selected = -1;
            selected = nullptr;
            if (twice && addable) {
                seek(snap((mouse.x - left) / (right - left) * state.duration));
                beginAdd(name);
                consumed = true;
            }
        }
    }
    if (down && !consumed && mouse.x >= left-4*dpi_) {
        state.running = false;
        state.scrubbing = true;
    }
    if (state.scrubbing) {
        seek(snap((mouse.x - left) / (right-left) * state.duration));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) state.scrubbing = false;
    }

    const float cursor = xx(std::min(state.time, state.duration));
    draw->AddLine({cursor, y+row*.76F}, {cursor, y+H}, IM_COL32(255, 100, 103, 255), 2 * dpi_);
    draw->AddTriangleFilled({cursor-6*dpi_,y+row*.71F}, {cursor+6*dpi_,y+row*.71F},
                            {cursor,y+row*1.06F}, IM_COL32(255, 100, 103, 255));
    draw->PopClipRect();

    const auto controls = [&] {
        const bool valid = selected.is_object();
        ImGui::BeginDisabled(!valid || state.drag);
        if (ui::button("Edit key")) { state.draft = selected; open = true; }
        observeWidget("story.timeline.edit");
        ImGui::SameLine();
        if (ui::button("Delete")) {
            action = request("remove");
            action.update({{"index", state.selected}, {"expected", selected}});
        }
        observeWidget("story.timeline.remove");
        ImGui::EndDisabled();
    };
    if (inspector > 0) {
        ImGui::SameLine(0, 8*dpi_);
        ImGui::BeginGroup();
        ImGui::TextDisabled("KEYFRAME");
        ImGui::Text("%s  /  %s", state.lane.c_str(), clockLabel(state.time).c_str());
        if (selected.is_object()) {
            ImGui::TextUnformatted(keyLabel(state.lane, selected).c_str());
        } else ImGui::TextDisabled("Select a diamond");
        controls();
        if (H > 138*dpi_) {
            const auto active = story::activeCues(node, state.time);
            ImGui::TextDisabled("Audio  /  %zu active", active.size());
            if (clip && state.lane == "audio")
                ImGui::TextDisabled("Clip  /  %.3f s", clip->at("length").get<double>());
        }
        ImGui::EndGroup();
    } else controls();

    if (open) ImGui::OpenPopup("Edit key###storyKey");
    if (ImGui::BeginPopup("Edit key###storyKey")) {
        ImGui::Text("%s  /  %s", state.node.c_str(), state.lane.c_str());
        ImGui::Separator();
        if (selected.is_object() && state.draft.is_object()) {
            editValues(state.lane, state.draft, document, sounds, *sequence.scene(),
                       [&](const std::string& name) { observeWidget("story.timeline.property." + name); });
            if (ui::button("Apply", {ui::ButtonVariant::Primary})) {
                action = request("set");
                action.update({{"index", state.selected}, {"key", state.draft}, {"expected", selected}});
                ImGui::CloseCurrentPopup();
            }
            observeWidget("story.timeline.apply");
            ImGui::SameLine();
        }
        if (ui::button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (action.is_object()) state.running = false;
    if (!state.running) state.audition.reset();
    if (action.is_object()) {
        const auto result = session.edit("story.timeline.key", action);
        if (!result) { storyError_ = session.lastError(); return; }
        storySnapshotRevision_ = 0;
        storyError_.clear();
        state.selected = -1;
        if (action.contains("key") && sequence.value()) {
            const auto& lines = sequence.value()->at("nodes");
            const auto next = std::find_if(lines.begin(), lines.end(), [&](const auto& n) { return n.at("id") == id; });
            if (next != lines.end()) {
                const auto keys = story::laneKeys(*next, state.lane, actorFor(state.lane, state.actor));
                const auto& key = action.at("key");
                if (state.lane == "audio") state.audio = key.at("entity").get<std::string>();
                for (std::size_t k = 0; k < keys.size(); ++k)
                    if (keys[k].at("time") == key.at("time") &&
                        keys[k].value("entity", "") == key.value("entity", "")) state.selected = static_cast<int>(k);
                if (!resized && action.at("action") == "set") seek(key.at("time").get<double>());
            }
        }
    }
}
} // namespace azurerender
#endif
