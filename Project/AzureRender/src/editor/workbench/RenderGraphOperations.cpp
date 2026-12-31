#include "editor/workbench/RenderTelemetry.hpp"
#include "editor/EditorSession.hpp"
#include "editor/commands/EditRegistry.hpp"

namespace azurerender {
namespace {
using Json = nlohmann::json;
using Canvas = ui::NodeGraphCanvas;

// History owns only the identity of the picked items, never a frame or GPU
// resource. Numeric IDs can be reused after a renderer or feature change.
Json selectionKey(const FrameRenderTelemetry* frame, const ui::NodeGraphCanvasState& c) {
    if (!frame) return {};
    const auto& g = frame->graph;
    const auto pass = [&](unsigned id) -> Json {
        if (id >= g.passes.size() || !g.passes[id].position) return nullptr;
        return Json::array({id, g.passes[id].name, g.passes[id].requestedQueue, g.passes[id].graphics});
    };
    const auto resource = [&](unsigned id) -> Json {
        if (id >= g.resources.size() || !g.resources[id].firstUse) return nullptr;
        return Json::array({id, g.resources[id].name, g.resources[id].kind});
    };
    Json key;
    if (c.selectedNode != ui::noGraphId) key["pass"] = pass(c.selectedNode);
    if (c.selectedResource != ui::noGraphId) key["resource"] = resource(c.selectedResource);
    if (c.selectedEdge < g.edges.size()) {
        const auto& e = g.edges[c.selectedEdge];
        key["edge"] = Json::array({pass(e.from), pass(e.to), e.kind, e.resource ? resource(*e.resource) : Json()});
    }
    return key;
}

Json schema(Json fields = Json::object(), Json required = Json::array()) {
    return {{"type", "object"}, {"properties", std::move(fields)}, {"required", std::move(required)}};
}

Json canvasSchema() {
    const Json pan = {{"type", "number"}, {"minimum", -Canvas::maxPan}, {"maximum", Canvas::maxPan}};
    const Json selection = {{"type", "integer"}, {"minimum", 0}, {"maximum", ui::noGraphId}};
    return schema({{"panX", pan}, {"panY", pan},
        {"zoom", {{"type", "number"}, {"minimum", Canvas::minZoom}, {"maximum", Canvas::maxZoom}}},
        {"selectedNode", selection}, {"selectedEdge", selection}, {"selectedResource", selection},
        {"focus", {{"type", "integer"}, {"minimum", 0}, {"maximum", static_cast<unsigned>(ui::GraphFocus::Search)}}},
        {"search", {{"type", "string"}, {"maxLength", 180}}}});
}
} // namespace

nlohmann::json encodeCanvas(const ui::NodeGraphCanvasState& c) {
    return {{"panX", c.panX}, {"panY", c.panY}, {"zoom", c.zoom}, {"selectedNode", c.selectedNode},
            {"selectedEdge", c.selectedEdge}, {"selectedResource", c.selectedResource},
            {"search", c.search}, {"focus", static_cast<unsigned>(c.focus)}};
}

void RenderTelemetry::setView(const Json& args) {
    if (args.empty()) throw EditRejection("Specify a graph view field");
    auto next = view_;
    next.frozen = args.value("frozen", next.frozen);
    if (next.frozen && !latest_) throw EditRejection("Wait for a completed frame before freezing");
    next.hud = args.value("hud", next.hud);
    next.clean = args.value("clean", next.clean);
    next.telemetry = args.value("telemetry", next.telemetry);
    next.groups = args.value("groups", next.groups);
    next.buffers = args.value("buffers", next.buffers);
    next.transients = args.value("transients", next.transients);
    next.barriers = args.value("barriers", next.barriers);
    if (args.contains("canvas")) {
        const auto& fields = args.at("canvas");
        auto& c = next.canvas;
        c.panX = fields.value("panX", c.panX);
        c.panY = fields.value("panY", c.panY);
        c.zoom = fields.value("zoom", c.zoom);
        c.search = fields.value("search", c.search);
        if (c.search.find('\0') != std::string::npos) throw EditRejection("Invalid graph search text");
        if (fields.contains("focus")) c.focus = static_cast<ui::GraphFocus>(fields.at("focus").get<unsigned>());
        else if (fields.contains("search")) c.focus = c.search.empty() ? ui::GraphFocus::FitAll : ui::GraphFocus::Search;
        c.selectedNode = fields.value("selectedNode", c.selectedNode);
        c.selectedEdge = fields.value("selectedEdge", c.selectedEdge);
        c.selectedResource = fields.value("selectedResource", c.selectedResource);
        const auto* graph = latest_ ? &latest_->graph : nullptr;
        if (c.selectedNode != ui::noGraphId && (!graph || c.selectedNode >= graph->passes.size() ||
            !graph->passes[c.selectedNode].position)) throw EditRejection("Inactive graph pass");
        if (c.selectedEdge != ui::noGraphId && (!graph || c.selectedEdge >= graph->edges.size()))
            throw EditRejection("Unknown graph edge");
        if (c.selectedResource != ui::noGraphId && (!graph || c.selectedResource >= graph->resources.size() ||
            !graph->resources[c.selectedResource].firstUse)) throw EditRejection("Inactive graph resource");
    }
    view_ = std::move(next);
}

void registerGraphOperations(EditRegistry& registry, EditorSession& session) {
    const Json toggle = {{"type", "boolean"}};
    const auto viewSchema = schema({{"frozen", toggle}, {"buffers", toggle}, {"transients", toggle},
        {"groups", toggle}, {"barriers", toggle}, {"telemetry", toggle}, {"hud", toggle},
        {"clean", toggle}, {"canvas", canvasSchema()}});
    // A study owns toolbar visibility across shots. Keep only the generic fallback
    // on the per-document graph, and only undo the toolbar when this edit touched it.
    const auto studyToolbar = [&session](const Json& fields) {
        return fields.contains("clean") && !session.playing() && session.projectView().active();
    };
    const auto viewCheckpoint = [&session, studyToolbar](const Json& fields) {
        auto& service = session.renderTelemetry();
        auto key = selectionKey(service.latest(), service.view_.canvas);
        const auto clean = studyToolbar(fields) ? std::optional<bool>(session.projectView().cleanView()) : std::nullopt;
        return [&session, &service, view = service.view_, key = std::move(key), clean] {
            auto next = view;
            if (key != selectionKey(service.latest(), next.canvas)) {
                next.canvas.selectedNode = next.canvas.selectedEdge = next.canvas.selectedResource = ui::noGraphId;
                next.canvas.focus = ui::GraphFocus::FitAll;
            }
            if (clean && session.projectView().active() && session.projectView().cleanView() != *clean)
                session.projectView().preview({{"clean", *clean}});
            service.view_ = std::move(next);
        };
    };
    const auto pinsCheckpoint = [&session] {
        auto& service = session.renderTelemetry();
        return [&service, pins = service.pins_] { service.pins_ = pins; };
    };
    registry.add({"graph.describe", 1, schema(), false, false, false},
        [&session](EditorContext&, const Json&) {
            const auto& telemetry = session.renderTelemetry();
            auto report = telemetry.describe();
            report["state"]["clean"] = session.projectCleanViewport(telemetry.state().clean);
            return report;
        });
    registry.addSession({"graph.view", 1, viewSchema, false, false, false},
        [&session, studyToolbar](EditorContext&, const Json& fields) -> Json {
            auto& t = session.renderTelemetry();
            if (studyToolbar(fields)) {
                auto graphFields = fields;
                graphFields.erase("clean");
                if (!graphFields.empty()) t.setView(graphFields);
                session.projectView().preview({{"clean", fields.at("clean")}});
            } else t.setView(fields);
            return fields;
        }, viewCheckpoint, SessionHistoryPolicy{false, true, {}, true});
    // Resolving a fit/search request also happens on redo or on a command from
    // the validation endpoint. Store its transform without a second undo step.
    registry.add({"graph.initialize", 1, schema({{"canvas", canvasSchema()}}, {"canvas"}), false, false, false},
        [&session](EditorContext&, const Json& fields) -> Json {
            auto& t = session.renderTelemetry();
            const auto& current = t.state().canvas;
            const auto& next = fields.at("canvas");
            if (!t.latest() || current.focus == ui::GraphFocus::None ||
                next.value("focus", 1U) != static_cast<unsigned>(ui::GraphFocus::None) ||
                next.value("search", current.search) != current.search ||
                next.value("selectedNode", current.selectedNode) != current.selectedNode ||
                next.value("selectedResource", current.selectedResource) != current.selectedResource ||
                next.value("selectedEdge", current.selectedEdge) != current.selectedEdge)
                throw EditRejection("No matching camera request");
            t.setView(fields);
            return nullptr;
        });
    registry.addSession({"graph.pin", 1, schema(), false, false, false},
        [&session](EditorContext&, const Json&) -> Json {
            auto& t = session.renderTelemetry();
            if (!t.latest()) throw EditRejection("Wait for a completed frame before pinning");
            if (t.pins_.size() == RenderTelemetry::pinLimit) throw EditRejection("Remove a snapshot before pinning");
            t.pins_.push_back(t.currentPin());
            return {{"index", t.pins_.size() - 1}};
        }, pinsCheckpoint);
    const Json index = {{"type", "integer"}, {"minimum", 0}, {"maximum", RenderTelemetry::pinLimit - 1}};
    registry.addSession({"graph.unpin", 1, schema({{"index", index}}, {"index"}), false, false, false},
        [&session](EditorContext&, const Json& args) -> Json {
            auto& pins = session.renderTelemetry().pins_;
            const auto i = args.at("index").get<unsigned>();
            if (i >= pins.size()) throw EditRejection("Unknown snapshot");
            pins.erase(pins.begin() + i);
            return {{"remaining", pins.size()}};
        }, pinsCheckpoint);
}
} // namespace azurerender
