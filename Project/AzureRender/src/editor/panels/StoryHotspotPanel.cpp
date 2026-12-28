#include "editor/ImGuiEditorLayer.hpp"

#include "assets/Layered2DProjection.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "ui/Widgets.hpp"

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

// Each variable can have one condition and one mutation per region. Keep the
// scalar form for == and assignment compatible with the director's v1 data.
template <typename Observe>
void editExpressions(Json& row, const Json& variables, bool condition, float dpi, Observe observe) {
    const auto* field = condition ? "when" : "set";
    ImGui::TextDisabled("%s", condition ? "CONDITIONS" : "ON CLICK");
    ImGui::PushID(field);
    if (variables.empty()) ImGui::TextDisabled("Declare a variable in Writing.");
    for (const auto& [name, value] : variables.items()) {
        ImGui::PushID(name.c_str());
        const auto widget = std::string("story.hotspot.") + field + "." + name;
        bool enabled = row.contains(field) && row.at(field).contains(name);
        if (ImGui::Checkbox(name.c_str(), &enabled)) {
            if (enabled) row[field][name] = value;
            else {
                row[field].erase(name);
                if (row[field].empty()) row.erase(field);
            }
        }
        observe(widget);
        if (enabled) {
            ImGui::SameLine();
            auto& term = row[field][name];
            Json operand = term.is_object() ? term.at("value") : term;
            const std::string scalar = condition ? "==" : "=";
            auto op = term.is_object() ? term.at("op").get<std::string>() : scalar;
            ImGui::SetNextItemWidth(68*dpi);
            if (ImGui::BeginCombo("##op", op.c_str())) {
                const auto choose = [&](const char* symbol, const char* action) {
                    if (ImGui::Selectable(symbol, op == symbol)) op = symbol;
                    observe(widget + ".op." + action);
                };
                choose(scalar.c_str(), "equals");
                if (condition) {
                    choose("!=", "ne");
                    if (operand.is_number()) {
                        choose(">=", "ge");
                        choose(">", "gt");
                        choose("<=", "le");
                        choose("<", "lt");
                    }
                } else if (operand.is_number()) {
                    choose("+=", "add");
                    choose("-=", "subtract");
                }
                ImGui::EndCombo();
            }
            observe(widget + ".op");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(std::max(60*dpi, ImGui::GetContentRegionAvail().x - 3*dpi));
            if (operand.is_boolean()) {
                auto b = operand.get<bool>();
                if (ImGui::Checkbox("##bool", &b)) operand = b;
            } else if (operand.is_number()) {
                auto x = operand.get<double>();
                if (ImGui::InputDouble("##amount", &x, 0, 0, "%.8g") && std::isfinite(x)) operand = x;
            } else {
                auto text = operand.get<std::string>();
                if (ui::inputText("##value", text)) operand = text;
            }
            if (op != scalar || (condition && term.is_object())) term = {{"op", op}, {"value", operand}};
            else term = operand;
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}
} // namespace

void ImGuiEditorLayer::commitStoryHotspot(const char* action, const Json& value) {
    auto& s = storyHotspot_;
    const auto id = value.at("id").get<std::string>();
    Json request = {{"action", action}, {"id", id}};
    if (request.at("action") != "add") request["expected"] = s.original;
    if (request.at("action") != "remove") request["value"] = value;
    const auto result = session_->edit("story.hotspot.edit", request);
    if (!result) {
        storyError_ = session_->lastError();
        return;
    }
    s.selected = id;
    s.original = s.draft = Json();
    storyError_.clear();
    storySnapshotRevision_ = 0;
}

void ImGuiEditorLayer::drawStoryHotspots(const Json& document) {
    auto& s = storyHotspot_;
    auto& sequence = session_->workbenchPresets().sequence();
    const auto& scene = *sequence.scene();
    const auto rows = document.value("hotspots", Json::array());
    if (s.node != storyDraftNode_) { s = {}; s.node = storyDraftNode_; }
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
    float seconds = static_cast<float>(sequence.cursor().seconds);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::max(87*dpi_, ImGui::GetContentRegionAvail().x - 5*dpi_));
    if (ImGui::SliderFloat("##regionFrame", &seconds, 0, static_cast<float>(std::max(.01, current->duration)), "%.3f s")) {
        auto cursor = sequence.cursor();
        cursor.seconds = seconds;
        sequence.seek(cursor);
    }
    observeWidget("story.hotspot.time");
    const auto begin = [&](bool copy) {
        auto& value = s.drawn;
        std::string id;
        unsigned count = 0;
        do { id = "area-" + std::to_string(++count); }
        while (std::any_of(rows.begin(), rows.end(), [&](const auto& item) { return item.at("id") == id; }));
        auto next = std::next(current);
        if (next == nodes.end()) next = nodes.begin();
        value = copy ? s.draft : Json{{"label", "Inspect"}, {"node", next->id}};
        value["id"] = id;
        value["source"] = s.node;
        s.create = true;
        s.drag = -1;
        storyError_.clear();
    };
    ImGui::BeginDisabled(s.drag >= 0 || rows.size() >= 256);
    if (ui::button("Draw new", {s.create ? ui::ButtonVariant::Primary : ui::ButtonVariant::Default})) begin(false);
    observeWidget("story.hotspot.add");
    ImGui::SameLine();
    ImGui::BeginDisabled(s.draft.is_null());
    if (ui::button("Draw copy", {ui::ButtonVariant::Default})) begin(true);
    observeWidget("story.hotspot.copy");
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (s.create) {
        ImGui::SameLine();
        if (ui::button("Cancel", {ui::ButtonVariant::Default})) { s.create = false; s.drag = -1; }
        ImGui::TextWrapped("Drag a rectangle in the viewport. Escape cancels.");
        return;
    }
    if (s.draft.is_null()) { ImGui::TextDisabled("No hotspots on this node."); return; }
    const float width = ImGui::GetContentRegionAvail().x;
    if (width > 435*dpi_) ImGui::SameLine();
    ImGui::SetNextItemWidth(std::min(176*dpi_, ImGui::GetContentRegionAvail().x));
    if (ImGui::BeginCombo("##region", s.selected.c_str())) {
        for (const auto& r : rows) {
            if (!belongs(r, s.node)) continue;
            const auto id = r.at("id").get<std::string>();
            if (ImGui::Selectable(id.c_str(), s.selected == id)) {
                s.selected = id;
                s.original = s.draft = r;
            }
            observeWidget("story.hotspot.choose." + id);
        }
        ImGui::EndCombo();
    }
    observeWidget("story.hotspot.selector");
    if (width > 605*dpi_) ImGui::SameLine();
    ImGui::BeginDisabled(s.original == s.draft);
    const bool apply = ui::button("Apply", {ui::ButtonVariant::Primary});
    observeWidget("story.hotspot.apply");
    ImGui::SameLine();
    if (ui::button("Reset", {ui::ButtonVariant::Default})) s.draft = s.original;
    ImGui::EndDisabled();
    ImGui::SameLine();
    const bool remove = ui::button("Delete", {ui::ButtonVariant::Danger});
    observeWidget("story.hotspot.remove");
    if (width > 906*dpi_) {
        ImGui::SameLine();
        ImGui::TextDisabled("Drag to move. Pull a corner to resize.");
    }
    if (apply || remove) {
        commitStoryHotspot(remove ? "remove" : "set", s.draft);
        return;
    }

    // Fit the docked Story Writing pane. With a narrow dock the same groups
    // wrap onto separate rows, while the edit controls stay above the fold.
    const int columns = width >= 900*dpi_ ? 4 : width >= 480*dpi_ ? 2 : 1;
    if (!ImGui::BeginTable("story.hotspot.properties", columns,
        ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) return;
    ImGui::TableNextColumn();
    std::vector<std::string> ids, layers;
    for (const auto& line : nodes) ids.push_back(line.id);
    for (const auto& item : scene.items) layers.push_back(item.id);
    const auto fieldWidth = [&] {
        ImGui::PushItemWidth(std::max(60*dpi_, ImGui::GetContentRegionAvail().x - 64*dpi_));
    };
    fieldWidth();
    auto label = s.draft.value("label", "");
    if (ui::inputText("Caption", label)) s.draft["label"] = label;
    selectProperty("On node", s.draft, "source", ids, "Any node");
    selectProperty("Go to", s.draft, "node", ids);
    ImGui::PopItemWidth();
    ImGui::TableNextColumn();
    fieldWidth();
    selectProperty("Follow", s.draft, "layer", layers, "Canvas");
    auto r = s.draft.at("rect").get<Rect>();
    const bool repositioned = ImGui::DragFloat2("Origin", r.data(), .25F, 0, 0, "%.2f");
    if (ImGui::DragFloat2("Size", r.data()+2, .25F, 0, 0, "%.2f") || repositioned) {
        for (unsigned i = 0; i < 2; ++i) {
            r[i] = std::clamp(r[i], 0.F, scene.size[i]-1);
            r[i+2] = std::clamp(r[i+2], 1.F, scene.size[i]-r[i]);
        }
        s.draft["rect"] = r;
    }
    ImGui::PopItemWidth();
    const auto vars = document.value("variables", Json::object());
    const auto observe = [&](const std::string& name) { observeWidget(name); };
    ImGui::TableNextColumn();
    editExpressions(s.draft, vars, true, dpi_, observe);
    ImGui::TableNextColumn();
    editExpressions(s.draft, vars, false, dpi_, observe);
    ImGui::EndTable();
}

void ImGuiEditorLayer::drawStoryHotspotOverlay(bool hovered) {
    auto& s = storyHotspot_;
    auto& sequence = session_->workbenchPresets().sequence();
    if (s.node != storyDraftNode_ || !sequence.frame() || sequence.cursor().id != s.node ||
        !viewportWidth_ || !viewportHeight_) return;
    const auto& scene = *sequence.scene();
    const auto& frame = *sequence.frame();
    const auto rows = storySnapshot_.at("document").value("hotspots", Json::array());
    const auto ioMouse = ImGui::GetMousePos();
    const ImVec2 corner{imageRect_[0], imageRect_[1]};
    const Point extent{static_cast<float>(viewportWidth_), static_cast<float>(viewportHeight_)};
    const Point scale{imageRect_[2]/extent[0], imageRect_[3]/extent[1]};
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
    const float radius = 5*dpi_;
    auto* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(corner, {corner.x+imageRect_[2], corner.y+imageRect_[3]}, true);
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
        if (selected) draw->AddRectFilled(lo, hi, IM_COL32(255,169,70,36), 3*dpi_);
        draw->AddRect(lo, hi, IM_COL32(18,19,44,225), 3*dpi_, 0, selected ? 4*dpi_ : 3*dpi_);
        draw->AddRect(lo, hi, color, 3*dpi_, 0, selected ? 2*dpi_ : dpi_);
        observeWidget("story.hotspot.box." + id, {lo.x,lo.y,hi.x-lo.x,hi.y-lo.y});
        if (hovered && ImGui::IsMouseHoveringRect(lo,hi)) { hit = row; handle = 0; }
        if (!selected) return;
        for (int k = 0; k < 4; ++k) {
            const ImVec2 c{k&1 ? hi.x : lo.x, k&2 ? hi.y : lo.y};
            draw->AddRectFilled({c.x-radius,c.y-radius}, {c.x+radius,c.y+radius}, IM_COL32(20,22,46,255), dpi_);
            draw->AddRectFilled({c.x-radius+dpi_,c.y-radius+dpi_}, {c.x+radius-dpi_,c.y+radius-dpi_}, color, dpi_);
            observeWidget("story.hotspot.corner." + std::to_string(k), {c.x-radius,c.y-radius,2*radius,2*radius});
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
        if (hi.x < corner.x || hi.y < corner.y || lo.x > corner.x + imageRect_[2] ||
            lo.y > corner.y + imageRect_[3]) return;
        const auto caption = id + "  >  " + row.at("node").get<std::string>() + (visible ? "" : "  [hidden]");
        const auto size = ImGui::CalcTextSize(caption.c_str());
        const float width = size.x + 10*dpi_, height = size.y + 4*dpi_;
        const float x = std::max(corner.x, std::min(lo.x, corner.x + imageRect_[2]-width));
        const auto overlaps = [&](float y) {
            if (y < corner.y || y+height > corner.y + imageRect_[3]) return true;
            return std::any_of(labels.begin(), labels.end(), [&](const Rect& box) {
                return x < box[2] && x+width > box[0] && y < box[3] && y+height > box[1];
            });
        };
        for (int i = 0; i < 8; ++i) {
            const float gap = 7*dpi_ + (i/2)*(height+2*dpi_);
            const float y = i%2 ? hi.y + gap : lo.y - gap - height;
            if (overlaps(y)) continue;
            labels.push_back({x, y, x+width, y+height});
            const bool hot = hovered && !s.create && s.drag < 0 &&
                             ImGui::IsMouseHoveringRect({x,y}, {x+width,y+height});
            if (hot) labelHit = &row;
            const auto color = selected ? IM_COL32(255,197,111,255) : IM_COL32(142,203,255,255);
            draw->AddRectFilled({x,y}, {x+width, y+height},
                hot ? IM_COL32(52,59,94,255) : IM_COL32(20,22,46,246), 3*dpi_);
            draw->AddText({x+5*dpi_,y+2*dpi_}, color, caption.c_str());
            observeWidget("story.hotspot.tag." + id, {x,y,width,height});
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
    if (valid && (s.create || result != s.rect)) commitStoryHotspot(s.create ? "add" : "set", candidate);
    else if (!s.create) candidate["rect"] = s.rect;
    s.create = false;
    s.drag = -1;
}
} // namespace azurerender
#endif
