#include "Canvas.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>

namespace azurerender::ui_editor {

Canvas& canvas(EditorSession& session) { return session.documentService<Canvas>(); }

void Canvas::invalidate() {
    drag.reset();
    rendered_ = 0;
}

void Canvas::configure(const Json& args) {
    const auto w = args.value("width", width), h = args.value("height", height);
    const auto dpi = args.value("density", density);
    const bool active = args.value("enabled", enabled);
    if (width != w || height != h || density != dpi || enabled != active) invalidate();
    width = w;
    height = h;
    density = dpi;
    enabled = active;
    snap = args.value("snap", snap);
    guides = args.value("guides", guides);
    if (!enabled) {
        painter_.clear();
        frame = {};
    }
}

void Canvas::rebuild(EditorSession& session, const UiDocumentModel& model) {
    auto& doc = document(session);
    try {
        frame = renderPreview({session.context().project(), doc.files(), model, width, height, density, &mock});
        error.clear();
    } catch (const std::exception& ex) {
        frame = {};
        error = ex.what();
    }
}
void Canvas::sync(EditorSession& session) {
    auto& doc = document(session);
    if (source_ != doc.files().reference) {
        mock = {};
        sheet.clear();
        selector.clear();
        source_ = doc.files().reference;
    }
    if (!doc.model() || !enabled || session.playing() || session.building()) return;
    if (drag && (drag->generation != doc.generation() || drag->key != doc.selection())) invalidate();
    if (rendered_ == doc.generation()) return;
    rebuild(session, *doc.model());
    rendered_ = doc.generation();
}

const Anchor& Canvas::current(const UiDocument& doc) const {
    const auto value = doc.model()->at(doc.selection()).get("data-ui-anchor");
    if (!value.empty()) return anchor(value);
    const auto* box = frame.find(doc.selection());
    if (!box) return anchors().front();
    const auto side = [&](const char* lo, const char* hi) {
        const auto set = [&](const char* key) {
            auto it = box->computed.find(key);
            return it != box->computed.end() && it->second != "auto";
        };
        return set(hi) && !set(lo) ? 2 : 0;
    };
    return anchors()[side("left", "right") + 3 * side("top", "bottom")];
}

Json Canvas::placement(const UiDocument& doc, const Rect& target, const Anchor& preset) const {
    const auto* box = frame.find(doc.selection());
    if (!box || doc.selection() == doc.model()->root()) throw EditRejection("Select a child on the canvas");
    const auto change = geometry(drag ? drag->original : *box, target, preset, current(doc));
    return {{"key", doc.selection()}, {"generation", doc.generation()},
            {"attributes", change.attributes}, {"styles", change.styles}};
}

Json Canvas::describe(const UiDocument& doc, bool details) const {
    Json result{{"width", width}, {"height", height}, {"density", density}, {"enabled", enabled},
                {"snap", snap}, {"guides", guides}, {"dragging", bool(drag)}, {"error", error},
                {"generation", rendered_}, {"meshes", frame.meshes.size()}, {"warnings", frame.warnings},
                {"mock", mock.describe()}};
    if (drag) {
        if (drag->guides.x) result["guideX"] = *drag->guides.x;
        if (drag->guides.y) result["guideY"] = *drag->guides.y;
    }
    if (doc.model() && rendered_ == doc.generation()) {
        if (const auto* selected = frame.find(doc.selection())) {
            result["bounds"] = selected->border;
            result["anchor"] = current(doc).name;
        }
        if (details) {
            result["nodes"] = Json::array();
            for (const auto& [key, box] : frame.boxes)
                result["nodes"].push_back({{"key", key}, {"id", doc.model()->at(key).get("id")},
                    {"bounds", box.border}, {"parent", box.containing}, {"computed", box.computed},
                    {"visible", box.visible}, {"overflowX", box.overflowX}, {"overflowY", box.overflowY},
                    {"clipped", box.clipped}, {"outside", box.outside}, {"text", box.text}});
        }
    }
    return result;
}

void Canvas::endFrame(EditorSession& session) {
    if (drawn_ != ImGui::GetFrameCount() || session.playing() || session.building()) {
        if (drag) invalidate();
        if (session.playing() || session.building()) {
            painter_.clear();
            rendered_ = 0;
        }
    }
}

void registerCanvas(EditRegistry& edits, EditorSession& session) {
    const Json size{{"type", "integer"}, {"minimum", 64}, {"maximum", 8192}}, flag{{"type", "boolean"}};
    edits.add({"ui.canvas", 1, {{"type", "object"}, {"properties", {
        {"enabled", flag}, {"width", size}, {"height", size}, {"guides", flag}, {"snap", flag},
        {"density", {{"type", "number"}, {"minimum", .5}, {"maximum", 4}}}}}}, false, false, true},
        [&session](EditorContext&, const Json& args) {
            auto& c = canvas(session);
            c.configure(args);
            c.sync(session);
            return c.describe(document(session), false);
        });
    const Json text{{"type", "string"}};
    edits.add({"ui.mock", 1, {{"type", "object"}, {"properties", {
        {"enabled", flag}, {"file", text}, {"language", text}, {"length", text}, {"state", text}}}}, false, false, true},
        [&session](EditorContext& ctx, const Json& args) {
            if (!document(session).model()) throw EditRejection("Open a UI document first");
            auto& c = canvas(session);
            c.sync(session);
            try { c.mock.configure(ctx.project(), args); }
            catch (const std::exception& ex) { throw EditRejection(ex.what()); }
            c.invalidate();
            c.sync(session);
            return c.describe(document(session), false);
        });
    edits.add({"ui.measure", 1, {{"type", "object"}}, false, false, true},
        [&session](EditorContext&, const Json&) {
            auto& c = canvas(session);
            c.sync(session);
            return c.describe(document(session), true);
        });
    edits.addSession({"ui.anchor", 1, {{"type", "object"}, {"properties", {{"name", {{"type", "string"}}}}},
                      {"required", {"name"}}}, false, false, true},
        [&session](EditorContext&, const Json& args) {
            auto& c = canvas(session);
            auto& doc = document(session);
            c.sync(session);
            const auto& preset = anchor(args.at("name"));
            const auto* box = c.frame.find(doc.selection());
            if (args.at("name") != preset.name || !box || !box->visible || c.drag)
                throw EditRejection("Expected a valid preset and visible element");
            doc.apply("ui.patch", c.placement(doc, aligned(*box, preset), preset));
            return doc.describe();
        }, [&session] { return document(session).checkpoint(); }, {false, false, {}, false, "ui-editor"});
}
} // namespace azurerender::ui_editor
