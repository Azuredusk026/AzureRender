#include "StoryControls.hpp"
#include "StoryTimelineFrame.hpp"
#include "plugins/narrative/document/StoryTimeline.hpp"
#include "ui/Widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace azurerender::story::timeline {
namespace {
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

struct Page { int first,count; };
Page choosePage(const Frame& frame) {
    auto& state=frame.state;
    const auto& lanes=frame.lanes;
    constexpr int pageSize=6;
    const auto total=static_cast<int>(lanes.size());
    const auto pages=(total+pageSize-1)/pageSize;
    state.lanePage=std::clamp(state.lanePage,0,pages-1);
    if (pages>1) {
        PropertyTable pagesTable("story.tracks");
        pagesTable.row(story::label("Tracks","軌道"),[&] {
            const auto label=std::to_string(state.lanePage+1)+" / "+std::to_string(pages);
            if (ImGui::BeginCombo("##lanePage",label.c_str())) {
                for (int page=0;page<pages;++page) {
                    const auto name=std::to_string(page+1)+"   "+lanes[page*pageSize].title;
                    if (ImGui::Selectable(name.c_str(),page==state.lanePage)) {
                        state.lanePage=page;
                        state.selected=-1;
                        state.lane=lanes[page*pageSize].name;
                    }
                    frame.edit.ui.observe("story.timeline.page."+std::to_string(page));
                }
                ImGui::EndCombo();
            }
            frame.edit.ui.observe("story.timeline.page");
            hint(story::label("Choose a page of keyframe tracks.","選擇關鍵影格軌道頁面。"));
        });
    }
    const int first=state.lanePage*pageSize;
    const int count=std::min(pageSize,total-first);
    return {first,count};
}

// One hit surface for the whole grid. The active gesture owns the pointer
// even when it leaves the selected lane.
struct Grid {
    const Frame& frame;
    TimelineState& state;
    const float dpi, W, H, inspector;
    const ImVec2 origin, mouse;
    const float x, y, w, row, label, left, right, center, plus;
    ImDrawList* draw;
    bool hover,down,twice,consumed=false;

    Grid(const Frame& f,int count)
        : frame(f),state(f.state),dpi(f.edit.ui.dpi),
          W(std::max(362.F*dpi,ImGui::GetContentRegionAvail().x)),
          H(std::clamp(ImGui::GetContentRegionAvail().y-162*dpi,122*dpi,280*dpi)),
          inspector(W>636*dpi ? std::min(210*dpi,W*.23F) : 0.F),
          origin(ImGui::GetCursorScreenPos()),mouse(ImGui::GetMousePos()),
          x(origin.x),y(origin.y),w(W-inspector),row(H/static_cast<float>(count+1)),
          label(126*dpi),left(x+label+10*dpi),right(x+w-14*dpi),
          center(.5F*ImGui::GetFontSize()),plus(x+label-12*dpi),draw(ImGui::GetWindowDrawList()) {
        ImGui::InvisibleButton("##storyTimeGrid",{w,H});
        hover=ImGui::IsItemHovered();
        down=hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        twice=down && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    }

    float xx(double seconds) const { return left+float(seconds/state.duration)*(right-left); }
    bool hit(float cx,float cy,float dx,float dy) const {
        return hover && std::abs(mouse.x-cx)<=dx && std::abs(mouse.y-cy)<=dy;
    }
    void ruler(Page page) const;
    void drawRow(const TimelineLane&,int i,Change&);
    void cursor() const;
};

void Grid::ruler(Page page) const {
    const auto [first,count]=page;
    draw->PushClipRect(origin, {x+w, y+H}, true);
    draw->AddRectFilled(origin, {x+w, y+H}, IM_COL32(26, 29, 37, 255), 4);
    draw->AddText({x+9*dpi, y+row*.5F-center}, IM_COL32(167, 176, 195, 255), story::label("Tracks","軌道"));
    for (int i = 0; i < count; ++i) {
        const float top = y + (i+1)*row;
        if ((i&1) == 0) draw->AddRectFilled({x,top}, {x+w,top+row}, IM_COL32(34, 38, 48, 255));
        if (state.lane == frame.lanes[first+i].name)
            draw->AddRectFilled({x,top}, {x+label,top+row}, IM_COL32(57, 65, 82, 255));
        draw->AddLine({x,top},{x+w,top}, IM_COL32(53, 58, 71, 255));
    }
    const int marks = std::clamp(int((right-left)/(62*dpi)), 2, 10);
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
    frame.edit.ui.observeRect("story.timeline.ruler", {left, y, right-left, row});
}

void Grid::drawRow(const TimelineLane& lane,int i,Change& change) {
    auto& selected=change.selected;
    auto& action=change.action;
    auto& open=change.open;
    const auto* clip=frame.clip;
    const bool showDraft=state.drag || (action.is_object() && action.contains("index") && action.contains("key"));
    const auto beginAdd = [&](const std::string& name) {
        state.running = false;
        // An earlier row may already have supplied this frame's inspector
        // value. Invalidate it together with the persisted selection.
        selected = nullptr;
        state.selected = -1;
        state.lane = name;
        try {
            action = frame.request("add");
            action["key"] = frame.lane(name)->create(state.time);
        } catch (const std::exception& error) {
            frame.edit.error = error.what();
            action = nullptr;
        }
    };
    const std::string name = lane.name, tag = "story.timeline." + name;
    const auto color = lane.color;
    const float cy = y + (i + 1.5F) * row;
    draw->AddRectFilled({x,cy-.36F*row}, {x+3*dpi,cy+.36F*row}, color, 1);
    draw->PushClipRect({x,cy-row*.5F},{plus-11*dpi,cy+row*.5F},true);
    draw->AddText({x+9*dpi,cy-center}, IM_COL32(230, 232, 241, 255), lane.title.c_str());
    draw->PopClipRect();
    Json keys;
    try { keys = laneKeys(frame.line, name, frame.actorFor(name),frame.sequence.graph()->projection().tracks()); }
    catch (const std::exception& error) { frame.edit.error = error.what(); return; }
    const bool transition=lane.style==TrackStyle::Transition;
    const bool audio=lane.style==TrackStyle::Audio;
    const bool addable=(!transition || keys.empty()) && (!audio || !frame.sounds.empty()) &&
        (lane.style!=TrackStyle::Actor || !state.actor.empty());
    const bool addHover = hit(plus, cy, 10*dpi, .44F*row);
    if (addable) {
        frame.edit.ui.observeRect(tag + ".add", {plus-9*dpi, cy-8*dpi, 18*dpi,16*dpi});
        draw->AddCircleFilled({plus,cy}, 7*dpi, addHover ? color : IM_COL32(83, 91, 110, 230));
        draw->AddLine({plus-4*dpi,cy},{plus+4*dpi,cy},IM_COL32_WHITE,1.5F);
        draw->AddLine({plus,cy-4*dpi},{plus,cy+4*dpi},IM_COL32_WHITE,1.5F);
        if (addHover) {
            ImGui::SetTooltip(story::label("Add %s key at %.3f s","新增 %s 關鍵影格至 %.3f 秒"), lane.title.c_str(), state.time);
            if (down) { beginAdd(name); consumed = true; }
        }
    }
    frame.edit.ui.observeRect(tag + ".lane", {left,cy-row*.44F,right-left,row*.88F});
    // The handle and both adjacent spans use the same live draft. Sort
    // display indices only, so crossing a neighbour preserves edit IDs.
    std::vector<std::size_t> visible;
    for (std::size_t k = 0; k < keys.size(); ++k)
        if (!audio || frame.sounds.size() < 2 || keys[k].at("entity") == state.audio) visible.push_back(k);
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
        if (transition) end = at + key.at("duration").get<double>();
        if (audio) {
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
        const float radius = std::min(6*dpi, .29F*row);
        const auto target = tag + "." + std::to_string(k);
        frame.edit.ui.observeRect(target, {px-7*dpi,cy-7*dpi,14*dpi,14*dpi});
        const bool hot = hit(px,cy,7*dpi,row*.42F);
        // A neighbouring key owns its diamond. Never give the edge
        // hit area priority over the next key's move gesture.
        const bool audioEdge=audio && tail>px+14*dpi &&
            (v+1==visible.size() || tail+14*dpi<xx(keys[visible[v+1]].at("time").get<double>()));
        const bool resize = (transition || audioEdge) && !hot && hit(tail,cy,7*dpi,row*.42F);
        if (tail > px+2) {
            const auto height = std::min(.36F * row, 12*dpi);
            draw->AddRectFilled({px,cy-height},{tail,cy+height}, (color & ~IM_COL32_A_MASK) |
                (ImU32(chosen ? 108 : 65) << IM_COL32_A_SHIFT), 2);
            if (transition || audioEdge) {
                frame.edit.ui.observeRect((audioEdge ? target : tag) + ".end", {tail-6*dpi,cy-7*dpi,12*dpi,14*dpi});
                draw->AddRectFilled({tail-2*dpi,cy-height},{tail+2*dpi,cy+height}, resize ? IM_COL32_WHITE : color);
            }
            const auto title = lane.label(key);
            if (audio && clip && clip->contains("peaks")) {
                const float inset = std::min(radius, (tail-px)*.2F);
                const double skip = inset * (end-at) / (tail-px);
                drawEnvelope(*draw, *clip, at-clipStart+skip, end-at-skip, px+inset, tail, cy, height, color);
            } else if (tail-px > ImGui::CalcTextSize(title.c_str()).x+22*dpi)
                draw->AddText({px+11*dpi,cy-center}, IM_COL32(226, 232, 245, 255), title.c_str());
        }
        const auto diamond = [&](float r, ImU32 tint) {
            draw->AddQuadFilled({px,cy-r},{px+r,cy},{px,cy+r},{px-r,cy},tint);
        };
        if (chosen || hot) diamond(radius+2*dpi, IM_COL32_WHITE);
        diamond(radius,color);
        if (chosen) selected = key;
        if ((hot || resize) && !state.drag) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            if (resize) ImGui::SetTooltip(story::label("End  %.3f s   /   Duration  %.3f s","結束  %.3f 秒   /   持續  %.3f 秒"),end,end-at);
            else ImGui::SetTooltip("%s   %.3f s   %s", lane.title.c_str(), at, lane.label(key).c_str());
            if (down && !consumed) {
                consumed = true;
                state.running = false;
                state.lane = name;
                state.selected = static_cast<int>(k);
                state.original = selected = state.draft = key;
                state.heldRevision = frame.edit.revision;
                state.drag = !twice;
                state.resize = state.drag && resize;
                state.mouseX = mouse.x;
                state.start = resize ? end : at;
                state.requested = -1;
                frame.seek(state.start);
                open = twice;
            }
        }
    }
    if (down && !consumed && hit((left+right)/2, cy, (right-left)/2, .47F*row)) {
        state.lane = name;
        state.selected = -1;
        selected = nullptr;
        if (twice && addable) {
            frame.seek(frame.snap((mouse.x - left) / (right - left) * state.duration));
            beginAdd(name);
            consumed = true;
        }
    }
}

void Grid::cursor() const {
    if (down && !consumed && mouse.x >= left-4*dpi) {
        state.running = false;
        state.scrubbing = true;
    }
    if (state.scrubbing) {
        frame.seek(frame.snap((mouse.x - left) / (right-left) * state.duration));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) state.scrubbing = false;
    }

    const float playhead = xx(std::min(state.time, state.duration));
    draw->AddLine({playhead, y+row*.76F}, {playhead, y+H}, IM_COL32(255, 100, 103, 255), 2 * dpi);
    draw->AddTriangleFilled({playhead-6*dpi,y+row*.71F}, {playhead+6*dpi,y+row*.71F},
                            {playhead,y+row*1.06F}, IM_COL32(255, 100, 103, 255));
    draw->PopClipRect();
}
} // namespace

GridSize drawGrid(const Frame& frame,const Json& document,Change& change) {
    const auto page=choosePage(frame);
    Grid grid(frame,page.count);
    grid.ruler(page);
    if (frame.state.drag) moveKey(frame,document,change,frame.state.duration/(grid.right-grid.left));
    for (int i=0;i<page.count;++i)
        grid.drawRow(frame.lanes[page.first+i],i,change);
    grid.cursor();
    return {grid.inspector,grid.H};
}
} // namespace azurerender::story::timeline
