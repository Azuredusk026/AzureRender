#include "StoryControls.hpp"
#include "StoryCanvasTools.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"

#include "assets/Layered2DProjection.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"
#include "plugins/narrative/panels/StoryExpressionControls.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace azurerender {
namespace {
using Json = nlohmann::json;
using Rect = Layered2DProjection::Rect;
using Point = Layered2DProjection::Point;

bool belongs(const Json& region, const std::string& node) {
    return !region.contains("source") || region.at("source") == node;
}

void selectProperty(const char* label, Json& row, const char* field,
                    const std::vector<std::string>& options, const char* fallback = nullptr) {
    const auto current = row.value(field, "");
    if (ImGui::BeginCombo(label, current.empty() && fallback ? fallback : current.c_str())) {
        if (fallback && ImGui::Selectable(fallback, current.empty())) row.erase(field);
        for (const auto& key : options)
            if (ImGui::Selectable(key.c_str(), current == key)) row[field] = key;
        ImGui::EndCombo();
    }
}

} // namespace

void story::HotspotTool::commit(const NodeEdit& ctx,const char* action,const Json& value) {
    auto& s = state_;
    const auto id = value.at("id").get<std::string>();
    Json request = {{"action", action}, {"id", id}};
    if (request.at("action") != "add") request["expected"] = s.original;
    if (request.at("action") != "remove") request["value"] = value;
    const auto result = ctx.session.edit("story.hotspot.edit", request);
    if (!result) {
        ctx.error = ctx.session.lastError();
        return;
    }
    s.selected = id;
    s.original = s.draft = Json();
    ctx.error.clear();
    ctx.revision = 0;
}

void story::HotspotTool::draw(const NodeEdit& ctx,const Json& document) {
    auto& s = state_;
    auto& sequence = narrative::sequence(ctx.session);
    const auto& scene = *sequence.scene();
    const auto rows = document.value("hotspots", Json::array());
    if (s.node != ctx.id) { s = {}; s.node = ctx.id; }
    auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& item) {
        return item.at("id") == s.selected && belongs(item, s.node);
    });
    if (row == rows.end()) row = std::find_if(rows.begin(), rows.end(),
        [&](const auto& item) { return belongs(item, s.node); });
    if (row != rows.end() && *row != s.original) {
        s.original = s.draft = *row;
        s.selected = row->at("id");
        s.drag = -1;
    } else if (row == rows.end()) {
        s.selected.clear();
        s.original = s.draft = Json();
    }
    const auto& nodes = sequence.nodes();
    const auto current = std::find_if(nodes.begin(), nodes.end(), [&](const auto& line) { return line.id == s.node; });
    if (current == nodes.end()) return;
    const auto begin = [&](bool copy) {
        auto& value = s.drawn;
        std::string id;
        unsigned count = 0;
        do { id = "area-" + std::to_string(++count); }
        while (std::any_of(rows.begin(), rows.end(), [&](const auto& item) { return item.at("id") == id; }));
        value = copy ? s.draft : Json{{"label", "Inspect"}};
        value.erase("node");
        value["id"] = id;
        value["source"] = s.node;
        s.create = true;
        s.drag = -1;
        ctx.error.clear();
    };
    {
        PropertyTable fields("story.hotspots");
        fields.row(label("Playhead","播放位置"),[&] {
            float seconds=static_cast<float>(sequence.cursor().seconds);
            if (ImGui::SliderFloat("##regionFrame",&seconds,0,static_cast<float>(std::max(.01,current->duration)),"%.3f s")) {
                auto cursor=sequence.cursor();
                cursor.seconds=seconds;
                sequence.seek(cursor);
            }
            ctx.ui.observe("story.hotspot.time");
            hint(label("Preview this hotspot at a specific time.","預覽指定時間的熱點。"));
        });
        fields.row(label("Draw","繪製"),[&] {
            if (s.create) {
                if (ui::button(label("Cancel","取消"),{ui::ButtonVariant::Default,false,false,
                                label("Cancel the current rectangle.","取消繪製目前的矩形。")})) {
                    s.create=false;
                    s.drag=-1;
                }
                ImGui::SameLine();
                ImGui::TextWrapped("%s",label("Drag in the scene. Esc cancels.","在場景中拖曳。按 Esc 取消。"));
                return;
            }
            ui::ScopedDisabled disabled(s.drag>=0 || rows.size()>=256,
                label("Finish the gesture or remove a hotspot first.","請完成拖曳或先移除一個熱點。"));
            if (ui::button(label("New Hotspot","新增熱點"),{ui::ButtonVariant::Default,false,false,
                           label("Draw a rectangle in Scene, then connect it in Graph.","在場景中繪製矩形，再到故事圖連接目標。")})) begin(false);
            ctx.ui.observe("story.hotspot.add");
            ImGui::SameLine();
            if (ui::button(label("Draw Copy","繪製副本"),{ui::ButtonVariant::Default,false,s.draft.is_null(),
                           s.draft.is_null() ? label("Select a hotspot to copy.","請選取要複製的熱點。") :
                           label("Copy the settings, then connect the new hotspot in Graph.","複製設定，再到故事圖連接新熱點。")})) begin(true);
            ctx.ui.observe("story.hotspot.copy");
        });
        if (s.create) return;
        if (s.draft.is_null()) {
            fields.row(label("Hotspot","熱點"),[] { ImGui::TextDisabled("%s",label("No hotspots on this node.","這個節點沒有熱點。")); });
            return;
        }
        fields.row(label("Hotspot","熱點"),[&] {
            if (ImGui::BeginCombo("##region",s.selected.c_str())) {
                for (const auto& region : rows) {
                    if (!belongs(region,s.node)) continue;
                    const auto id=region.at("id").get<std::string>();
                    if (ImGui::Selectable(id.c_str(),s.selected==id)) {
                        s.selected=id;
                        s.original=s.draft=region;
                    }
                    ctx.ui.observe("story.hotspot.choose."+id);
                }
                ImGui::EndCombo();
            }
            ctx.ui.observe("story.hotspot.selector");
            hint(label("Select a hotspot. Drag its corners in the scene to resize.","選取熱點。在場景拖曳角落可調整大小。"));
        });
        fields.row(label("Caption","標題"),[&] {
            auto text=s.draft.value("label","");
            if (ui::inputText("##caption",text)) s.draft["label"]=text;
        });
        fields.row(label("Follow","跟隨"),[&] {
            std::vector<std::string> layers;
            for (const auto& item : scene.items) layers.push_back(item.id);
            selectProperty("##layer",s.draft,"layer",layers,label("Canvas","畫布"));
        });
        auto r=s.draft.at("rect").get<Rect>();
        bool moved=false;
        fields.row(label("Origin","原點"),[&] {
            moved=ImGui::DragFloat2("##origin",r.data(),.25F,0,0,"%.2f");
        });
        fields.row(label("Size","大小"),[&] {
            if (ImGui::DragFloat2("##size",r.data()+2,.25F,0,0,"%.2f") || moved) {
                for (unsigned i=0;i<2;++i) {
                    r[i]=std::clamp(r[i],0.F,scene.size[i]-1);
                    r[i+2]=std::clamp(r[i+2],1.F,scene.size[i]-r[i]);
                }
                s.draft["rect"]=r;
            }
        });
        fields.row(label("Destination","目的地"),[&] {
            ImGui::TextWrapped("%s",s.draft.value("node",label("Connect this hotspot in Graph","請到故事圖連接此熱點")).c_str());
            hint(label("Drag this hotspot’s output in the graph to reroute it.","在故事圖中拖曳熱點輸出以改變連線。"));
        });
        bool apply=false,remove=false;
        fields.row(label("Changes","變更"),[&] {
            const bool unchanged=s.original==s.draft;
            const auto* clean=label("Edit a property to enable this action.","請先修改屬性。");
            apply=ui::button(label("Apply","套用"),{ui::ButtonVariant::Default,false,unchanged,unchanged ? clean :
                             label("Apply the hotspot changes.","套用熱點變更。")});
            ctx.ui.observe("story.hotspot.apply");
            ImGui::SameLine();
            if (ui::button(label("Reset","重設"),{ui::ButtonVariant::Default,false,unchanged,unchanged ? clean :
                           label("Discard the changes to this hotspot.","捨棄此熱點的變更。")})) s.draft=s.original;
            ImGui::SameLine();
            remove=ui::button(label("Delete","刪除"),{ui::ButtonVariant::Danger,false,false,
                              label("Remove this hotspot from the story.","從故事中移除此熱點。")});
            ctx.ui.observe("story.hotspot.remove");
        });
        if (apply || remove) {
            commit(ctx,remove ? "remove" : "set",s.draft);
            return;
        }
    }
    const auto vars=document.value("variables",Json::object());
    const auto observe=[&](const std::string& name){ ctx.ui.observe(name); };
    ImGui::SeparatorText(label("Conditions","條件"));
    editExpressions(ctx.session.context(),s.draft,vars,true,ctx.ui.dpi,"story.hotspot.",observe);
    ImGui::SeparatorText(label("On Click","按一下時"));
    editExpressions(ctx.session.context(),s.draft,vars,false,ctx.ui.dpi,"story.hotspot.",observe);
}

void story::HotspotTool::overlay(const NodeEdit& ctx,const Json& document,const EditorViewportCanvas& canvas) {
    const bool hovered=canvas.hovered;
    auto& s = state_;
    auto& sequence = narrative::sequence(ctx.session);
    if (s.node != ctx.id || !sequence.frame() || sequence.cursor().id != s.node ||
        !canvas.width || !canvas.height) return;
    const auto& scene = *sequence.scene();
    const auto& frame = *sequence.frame();
    const auto rows = document.value("hotspots", Json::array());
    const auto ioMouse = ImGui::GetMousePos();
    const ImVec2 corner{canvas.image[0], canvas.image[1]};
    const Point extent{static_cast<float>(canvas.width), static_cast<float>(canvas.height)};
    const Point scale{canvas.image[2]/extent[0], canvas.image[3]/extent[1]};
    const auto mapping = [&](const Json& region) {
        return Layered2DProjection::make(scene, frame, extent, region.value("layer", ""));
    };
    const auto pointer = [&](const Json& region) {
        auto p = mapping(region).unproject({(ioMouse.x-corner.x)/scale[0], (ioMouse.y-corner.y)/scale[1]});
        for (unsigned i = 0; i < 2; ++i) p[i] = std::clamp(std::round(p[i]*4)/4, 0.F, scene.size[i]);
        return p;
    };
    if (ImGui::IsKeyPressed(ImGuiKey_Escape) || (s.drag >= 0 && !ImGui::IsWindowFocused())) {
        if (s.drag >= 0 && !s.create) s.draft["rect"] = s.rect;
        s.drag = -1;
        s.create = false;
        return;
    }
    // Mouse coordinates and all handles refer to the same frame, including
    // the final position on button release. Publish only after drawing.
    if (s.drag >= 0) {
        auto& candidate = s.create ? s.drawn : s.draft;
        const auto now = pointer(candidate);
        auto result = s.rect;
        for (unsigned i = 0; i < 2; ++i) {
            const float delta = now[i] - s.start[i];
            if (s.drag == 0)
                result[i] = std::clamp(s.rect[i]+delta, 0.F, std::max(0.F, scene.size[i]-s.rect[i+2]));
            else {
                const bool high = ((s.drag-1) & (1<<i)) != 0;
                const float anchor = s.create ? s.start[i] : s.rect[i] + (high ? 0 : s.rect[i+2]);
                const float edge = s.create ? now[i] :
                    std::clamp(s.rect[i]+(high ? s.rect[i+2] : 0)+delta, 0.F, scene.size[i]);
                result[i] = std::min(anchor, edge);
                result[i+2] = std::abs(anchor-edge);
            }
        }
        candidate["rect"] = result;
    }
    const float radius = 5*ctx.ui.dpi;
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(corner, {corner.x+canvas.image[2], corner.y+canvas.image[3]}, true);
    struct ScreenRect { ImVec2 lo, hi; bool visible; };
    const auto bounds = [&](const Json& row) {
        const auto p = mapping(row);
        const auto rect = p.project(row.at("rect").get<Rect>());
        const ImVec2 lo{corner.x + rect[0]*scale[0], corner.y + rect[1]*scale[1]};
        const ImVec2 hi{lo.x + rect[2]*scale[0], lo.y + rect[3]*scale[1]};
        return ScreenRect{lo, hi, p.visible};
    };
    Json hit;
    int handle = -1;
    const auto paint = [&](const Json& row, bool selected) {
        const auto id = row.at("id").get<std::string>();
        const auto box = bounds(row);
        const auto lo = box.lo, hi = box.hi;
        const ImU32 color = selected ? IM_COL32(255,197,111,255) : IM_COL32(112,186,255,235);
        if (selected) draw->AddRectFilled(lo, hi, IM_COL32(255,169,70,36), 3*ctx.ui.dpi);
        draw->AddRect(lo, hi, IM_COL32(18,19,44,225), 3*ctx.ui.dpi, 0, selected ? 4*ctx.ui.dpi : 3*ctx.ui.dpi);
        draw->AddRect(lo, hi, color, 3*ctx.ui.dpi, 0, selected ? 2*ctx.ui.dpi : ctx.ui.dpi);
        ctx.ui.observeRect("story.hotspot.box." + id, {lo.x,lo.y,hi.x-lo.x,hi.y-lo.y});
        if (hovered && ImGui::IsMouseHoveringRect(lo,hi)) { hit = row; handle = 0; }
        if (!selected) return;
        for (int k = 0; k < 4; ++k) {
            const ImVec2 c{k&1 ? hi.x : lo.x, k&2 ? hi.y : lo.y};
            draw->AddRectFilled({c.x-radius,c.y-radius}, {c.x+radius,c.y+radius}, IM_COL32(20,22,46,255), ctx.ui.dpi);
            draw->AddRectFilled({c.x-radius+ctx.ui.dpi,c.y-radius+ctx.ui.dpi}, {c.x+radius-ctx.ui.dpi,c.y+radius-ctx.ui.dpi}, color, ctx.ui.dpi);
            ctx.ui.observeRect("story.hotspot.corner." + std::to_string(k), {c.x-radius,c.y-radius,2*radius,2*radius});
            if (hovered && std::abs(ioMouse.x-c.x) <= radius*1.6F && std::abs(ioMouse.y-c.y) <= radius*1.6F) {
                hit = row;
                handle = k+1;
            }
        }
    };
    for (const auto& r : rows)
        if (belongs(r,s.node) && r.at("id") != s.selected) paint(r, false);
    if (!s.draft.is_null() && belongs(s.draft, s.node)) paint(s.draft, !s.create);
    if (s.drag == 5) paint(s.drawn, true);
    // A single prop can have mutually exclusive branches. Place their labels
    // in document order so changing the selection never moves a click target.
    std::vector<Rect> labels;
    const Json* labelHit = nullptr;
    const auto label = [&](const Json& row, bool selected) {
        const auto id = row.at("id").get<std::string>();
        const auto [lo, hi, visible] = bounds(row);
        if (hi.x < corner.x || hi.y < corner.y || lo.x > corner.x + canvas.image[2] ||
            lo.y > corner.y + canvas.image[3]) return;
        const auto caption = id + "  >  " + row.value("node",story::label("Not connected","未連線")) + (visible ? "" : story::label("  [hidden]","  [隱藏]"));
        const auto size = ImGui::CalcTextSize(caption.c_str());
        const float width = size.x + 10*ctx.ui.dpi, height = size.y + 4*ctx.ui.dpi;
        const float x = std::max(corner.x, std::min(lo.x, corner.x + canvas.image[2]-width));
        const auto overlaps = [&](float y) {
            if (y < corner.y || y+height > corner.y + canvas.image[3]) return true;
            return std::any_of(labels.begin(), labels.end(), [&](const Rect& box) {
                return x < box[2] && x+width > box[0] && y < box[3] && y+height > box[1];
            });
        };
        for (int i = 0; i < 8; ++i) {
            const float gap = 7*ctx.ui.dpi + (i/2)*(height+2*ctx.ui.dpi);
            const float y = i%2 ? hi.y + gap : lo.y - gap - height;
            if (overlaps(y)) continue;
            labels.push_back({x, y, x+width, y+height});
            const bool hot = hovered && !s.create && s.drag < 0 &&
                             ImGui::IsMouseHoveringRect({x,y}, {x+width,y+height});
            if (hot) labelHit = &row;
            const auto color = selected ? IM_COL32(255,197,111,255) : IM_COL32(142,203,255,255);
            draw->AddRectFilled({x,y}, {x+width, y+height},
                hot ? IM_COL32(52,59,94,255) : IM_COL32(20,22,46,246), 3*ctx.ui.dpi);
            draw->AddText({x+5*ctx.ui.dpi,y+2*ctx.ui.dpi}, color, caption.c_str());
            ctx.ui.observeRect("story.hotspot.tag." + id, {x,y,width,height});
            break;
        }
    };
    for (const auto& row : rows) {
        const bool active = !s.draft.is_null() && row.at("id") == s.selected;
        const auto& value = active ? s.draft : row;
        if (belongs(value, s.node)) label(value, active && !s.create);
    }
    if (s.drag == 5) label(s.drawn, true);
    draw->PopClipRect();
    if (labelHit && handle <= 0) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && labelHit->at("id") != s.selected) {
            s.selected = labelHit->at("id");
            s.original = s.draft = *labelHit;
        }
        return;
    }
    const int drag = s.drag >= 0 ? s.drag : handle;
    if (hovered || s.drag >= 0) {
        if (s.create) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        else if (drag == 0) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        else if (drag > 0) ImGui::SetMouseCursor(drag == 1 || drag == 4 ?
            ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);
    }
    if (hovered && s.drag < 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && (s.create || handle >= 0)) {
        if (s.create) {
            s.start = pointer(s.drawn);
            s.drawn["rect"] = Rect{s.start[0], s.start[1], 0, 0};
            s.drag = 5;
        } else {
            if (hit.at("id") != s.selected) {
                s.selected = hit.at("id");
                s.original = s.draft = hit;
            }
            s.start = pointer(s.draft);
            s.rect = s.draft.at("rect").get<Rect>();
            s.drag = handle;
        }
    }
    if (s.drag < 0) return;
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) return;
    auto& candidate = s.create ? s.drawn : s.draft;
    const auto result = candidate.at("rect").get<Rect>();
    const bool valid = result[2] >= 1 && result[3] >= 1 && Layered2DProjection::valid(result, scene.size);
    if (valid && (s.create || result != s.rect)) commit(ctx,s.create ? "add" : "set", candidate);
    else if (!s.create) candidate["rect"] = s.rect;
    s.create = false;
    s.drag = -1;
}
} // namespace azurerender
#endif
