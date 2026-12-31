#include "Canvas.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace azurerender::ui_editor {
namespace {
constexpr ImU32 accent = IM_COL32(110, 196, 255, 255);
constexpr ImU32 alignment = IM_COL32(247, 139, 218, 255);
constexpr ImU32 ruler = IM_COL32(255, 198, 105, 235);
constexpr ImU32 ink = IM_COL32(22, 28, 44, 239);
constexpr ImGuiMouseCursor cursors[] = {ImGuiMouseCursor_ResizeNWSE, ImGuiMouseCursor_ResizeNS,
    ImGuiMouseCursor_ResizeNESW, ImGuiMouseCursor_ResizeEW, ImGuiMouseCursor_ResizeNWSE,
    ImGuiMouseCursor_ResizeNS, ImGuiMouseCursor_ResizeNESW, ImGuiMouseCursor_ResizeEW};

Rect projected(const Rect& r, Point origin, float scale) {
    return {origin[0] + r[0] * scale, origin[1] + r[1] * scale, r[2] * scale, r[3] * scale};
}
ImVec2 start(const Rect& r) { return {r[0], r[1]}; }
ImVec2 end(const Rect& r) { return {r[0] + r[2], r[1] + r[3]}; }

int hitGrip(Rect r, Point p, float radius) {
    int hit = -1;
    for (int i = 0; i < 8; ++i) {
        const auto center = grip(r, handles[i]);
        const float d = std::hypot(center[0] - p[0], center[1] - p[1]);
        if (d <= radius) { radius = d; hit = i; }
    }
    return hit;
}

void rule(ImDrawList& draw, ImVec2 a, ImVec2 b, float distance) {
    if (std::abs(distance) < .5f) return;
    draw.AddLine(a, b, ruler);
    char text[32];
    std::snprintf(text, sizeof(text), "%.0f", double(distance));
    const auto size = ImGui::CalcTextSize(text);
    const ImVec2 pos{(a.x + b.x - size.x) * .5f, (a.y + b.y - size.y) * .5f};
    draw.AddRectFilled({pos.x - 3, pos.y - 1}, {pos.x + size.x + 3, pos.y + size.y + 1}, ink, 2);
    draw.AddText(pos, ruler, text);
}
void drawMargins(ImDrawList& draw, const Rect& box, const Rect& parent, float scale) {
    const float x = box[0] + box[2] * .5f, y = box[1] + box[3] * .5f;
    const auto a = start(box), b = end(box), p = start(parent), q = end(parent);
    rule(draw, {p.x, y}, {a.x, y}, (a.x - p.x) / scale);
    rule(draw, {x, p.y}, {x, a.y}, (a.y - p.y) / scale);
    rule(draw, {b.x, y}, {q.x, y}, (q.x - b.x) / scale);
    rule(draw, {x, b.y}, {x, q.y}, (q.y - b.y) / scale);
}
void drawAnchors(ImDrawList& draw, const Rect& parent, const Anchor& preset, float radius) {
    const auto matches = [](Align a, int k) {
        return a == Align::Stretch ? k != 1 : static_cast<int>(a) == k;
    };
    for (int y = 0; y <= 2; ++y) for (int x = 0; x <= 2; ++x) {
        if (!matches(preset.axis[0], x) || !matches(preset.axis[1], y)) continue;
        const float cx = parent[0] + x * .5f * parent[2], cy = parent[1] + y * .5f * parent[3];
        draw.AddQuadFilled({cx, cy - radius}, {cx + radius, cy}, {cx, cy + radius}, {cx - radius, cy}, ruler);
    }
}
} // namespace

void Canvas::pointer(EditorSession& session, const EditorViewportCanvas& view, Point origin, float scale) {
    auto& doc = document(session);
    auto& io = ImGui::GetIO();
    const auto pixel = io.MousePos;
    const Point mouse{(pixel.x - origin[0]) / scale, (pixel.y - origin[1]) / scale};
    const auto owner = ImGui::GetID("ui-editor.pointer");
    // A sampled 2D stage owns the scene camera. A HUD still moves in screen
    // coordinates, independently of that camera. Live UI ownership is checked in draw().
    if (io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        if (drag) { invalidate(); sync(session); }
        return;
    }
    if (!drag) {
        if (!view.hovered || io.KeyAlt) return;
        Key key = doc.selection();
        const auto* box = frame.find(key);
        int handle = -1;
        if (box && box->visible && key != doc.model()->root())
            handle = hitGrip(box->border, mouse, 7.f * view.ui.dpi / scale);
        if (handle < 0) {
            if (!contains({0, 0, float(width), float(height)}, mouse)) return;
            // A selected container may have children covering its entire area.
            // Ctrl explicitly picks through it, otherwise move the selection.
            if (io.KeyCtrl || key == doc.model()->root() || !box || !box->visible || !contains(box->border, mouse)) {
                key = none;
                for (auto it = frame.order.rbegin(); it != frame.order.rend(); ++it) {
                    const auto& item = frame.boxes.at(*it);
                    if (item.visible && *it != doc.model()->root() && contains(item.border, mouse)) {
                        key = *it;
                        break;
                    }
                }
            }
        }
        if (key == none) return;
        ImGui::SetMouseCursor(handle < 0 ? ImGuiMouseCursor_ResizeAll : cursors[handle]);
        if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return;
        if (key != doc.selection() && !session.edit("ui.select", {{"key", key}})) return;
        ImGui::SetKeyOwner(ImGuiKey_MouseLeft, owner, ImGuiInputFlags_LockUntilRelease);
        const auto& hit = frame.boxes.at(key);
        drag.emplace(Drag{doc.generation(), key, handle < 0 ? 0 : handles[handle], mouse, hit, hit.border,
                          {hit.containing, {0, 0, float(width), float(height)}}, {}});
        for (auto sibling : doc.model()->at(doc.model()->at(key).parent).children) {
            const auto* b = frame.find(sibling);
            if (sibling != key && b && b->visible) drag->targets.push_back(b->border);
        }
    }
    auto& g = *drag;
    const Point delta{mouse[0] - g.origin[0], mouse[1] - g.origin[1]};
    const auto moved = std::hypot(delta[0], delta[1]) * scale > 1.5f;
    auto next = g.original.border;
    if (moved) next = adjust(next, g.handle, delta, g.targets, snap && !io.KeyShift ? 5.f * view.ui.dpi / scale : 0, g.guides);
    else g.guides = {};
    if (io.MouseDown[ImGuiMouseButton_Left]) {
        if (g.draft != next) {
            g.draft = next;
            const auto& preset = current(doc);
            const auto change = geometry(g.original, next, preset, preset);
            if (next == g.original.border) rebuild(session, *doc.model());
            else rebuild(session, UiDocumentModel(doc.model()->patch(g.key, change)));
        }
        return;
    }
    if (moved && next != g.original.border) {
        const auto result = session.edit("ui.patch", placement(doc, next, current(doc)));
        if (!result) doc.error = result.diagnostics.dump();
    }
    if (moved || g.draft != g.original.border) invalidate();
    else drag.reset();
    sync(session);
}

void Canvas::draw(EditorSession& session, const EditorViewportCanvas& view) {
    if (!enabled || session.playing() || session.building() || !usable(view.image)) return;
    if (view.gameUi || (!session.workspace().visible("ui-hierarchy") &&
                        !session.workspace().visible("ui-inspector") && !session.workspace().visible("ui-palette"))) {
        if (view.gameUi) invalidate();
        return;
    }
    auto& doc = document(session);
    if (!doc.model()) return;
    drawn_ = ImGui::GetFrameCount();
    sync(session);
    const float scale = std::min(view.image[2] / width, view.image[3] / height);
    const Point origin{view.image[0] + (view.image[2] - width * scale) * .5f,
                       view.image[1] + (view.image[3] - height * scale) * .5f};
    const Rect area{origin[0], origin[1], width * scale, height * scale};
    view.ui.observeRect("ui.canvas", area);
    if (error.empty()) {
        try { pointer(session, view, origin, scale); }
        catch (const std::exception& ex) { doc.error = ex.what(); invalidate(); }
    }
    auto& draw = *ImGui::GetWindowDrawList();
    draw.PushClipRect(start(view.image), end(view.image), true);
    const auto a = start(area), b = end(area);
    constexpr ImU32 shade = IM_COL32(14, 17, 29, 173);
    draw.AddRectFilled(start(view.image), {a.x, end(view.image).y}, shade);
    draw.AddRectFilled({b.x, view.image[1]}, end(view.image), shade);
    draw.AddRectFilled({a.x, view.image[1]}, {b.x, a.y}, shade);
    draw.AddRectFilled({a.x, b.y}, {b.x, end(view.image).y}, shade);
    draw.PushClipRect(a, b, true);
    painter_.draw(frame, origin, scale);
    if (mock.enabled) for (const auto& [key, box] : frame.boxes) {
        if (!box.visible || !box.issue()) continue;
        const auto rect = projected(box.border, origin, scale);
        const auto line = box.clipped || box.outside ? IM_COL32(255, 100, 124, 255) : ruler;
        draw.AddRect(start(rect), end(rect), line, 0, 2 * view.ui.dpi);
        draw.AddCircleFilled({rect[0] + rect[2], rect[1]}, 5 * view.ui.dpi, line);
    }
    draw.PopClipRect();
    draw.AddRect(a, b, IM_COL32(163, 182, 225, 180));
    const auto* selected = frame.find(doc.selection());
    if (selected && selected->visible && doc.selection() != doc.model()->root()) {
        const auto box = projected(selected->border, origin, scale);
        const auto parent = projected(selected->containing, origin, scale);
        view.ui.observeRect("ui.selection", box);
        if (guides) {
            drawMargins(draw, box, parent, scale);
            drawAnchors(draw, parent, current(doc), 6 * view.ui.dpi);
            if (drag) {
                if (drag->guides.x) {
                    const auto x = origin[0] + *drag->guides.x * scale;
                    draw.AddLine({x, a.y}, {x, b.y}, alignment, 1.5f);
                }
                if (drag->guides.y) {
                    const auto y = origin[1] + *drag->guides.y * scale;
                    draw.AddLine({a.x, y}, {b.x, y}, alignment, 1.5f);
                }
            }
        }
        draw.AddRect(start(box), end(box), accent, 0, 1.5f);
        for (int i = 0; i < 8; ++i) {
            auto pos = grip(box, handles[i]);
            const float size = 4 * view.ui.dpi;
            const Rect handle{pos[0] - size, pos[1] - size, size * 2, size * 2};
            draw.AddRectFilled(start(handle), end(handle), ink);
            draw.AddRect(start(handle), end(handle), accent);
            view.ui.observeRect("ui.handle." + std::to_string(i), handle);
        }
    }
    draw.PopClipRect();
}
} // namespace azurerender::ui_editor
