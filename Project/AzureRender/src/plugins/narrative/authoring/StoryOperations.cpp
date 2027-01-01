#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/authoring/StoryOperations.hpp"

#include "editor/EditorSession.hpp"
#include "editor/commands/EditRegistry.hpp"
#include "plugins/narrative/authoring/StoryAuthoring.hpp"
#include "StoryCommandEdits.hpp"
#include "plugins/narrative/preview/DirectorPreview.hpp"
#include "plugins/narrative/authoring/StoryCast.hpp"
#include "plugins/narrative/authoring/StoryDiagnostics.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "plugins/narrative/authoring/StorySourceSession.hpp"
#include "plugins/narrative/authoring/StoryStrings.hpp"

#include <nlohmann/json.hpp>

namespace azurerender {
namespace {
using Json = nlohmann::json;

Json object(Json properties = Json::object(), Json required = Json::array()) {
    return {{"type", "object"}, {"properties", std::move(properties)}, {"required", std::move(required)}};
}
Json text(std::size_t maxLength = 65536) {
    return {{"type", "string"}, {"maxLength", maxLength}};
}
}

void registerStoryOperations(EditRegistry& registry, EditorSession& session) {
    registry.add({"story.variable.references",1,object({
            {"id",text(64)},{"offset",{{"type","integer"},{"minimum",0},{"maximum",4294967295u}}}}),
            false,false,false},
        [&session](EditorContext& context,const Json& args) {
            auto& source=narrative::source(session);
            const auto& document=source.document();
            return story::variableReferences(context,document,args.value("id",""),
                                             args.value("offset",std::size_t{0}),source.asset());
        });

    registry.add({"story.cast.plan", 1, object({{"source", text(64)}}, {"source"}), false, false, false},
        [&session](EditorContext&, const Json& args) {
            const auto& document = narrative::source(session).document();
            const auto& scene = narrative::sequence(session).scene();
            if (!scene) throw std::invalid_argument("Open a layered scene to inspect cast layers.");
            return story::castPlan(document, *scene, args.at("source").get<std::string>());
        });

    registry.add({"story.describe", 1, object(), false, false, false},
        [&session](EditorContext&, const Json&) { return narrative::source(session).describe(); });

    registry.add({"story.locale.export", 1, object({{"byChapter", {{"type","boolean"}}}, {"locale", text(64)}}),
                  false, false, true},
        [&session](EditorContext& context, const Json& args) {
            auto& source=narrative::source(session);
            const auto& document=source.document();
            if (!source.asset().empty()) throw std::invalid_argument("String export requires a project language table.");
            return story::exportStrings(context, document,
                                        args.value("byChapter", false), args.value("locale", ""));
        });

    const auto checkpoint = [&session] { return narrative::source(session).checkpoint(); };
    // Checkpoints retain the graph, pending connections, layout and cursor.
    // The source session owns publication and checks the disk snapshot.
    const SessionHistoryPolicy nodeHistory{false, true, "node", false, story::historyScope};
    story::registerCommandEdits(registry,session);
    story::registerGraphEdits(registry,session);
    const Json seconds = {{"type", "number"}, {"minimum", 0}, {"maximum", 86400}};
    registry.add({"story.source.status", 1, object(), false, false, false},
        [&session](EditorContext&, const Json&) {
            auto& source = narrative::source(session);
            source.synchronize();
            return source.status();
        });
    registry.addSession({"story.source.split",1,object(),false,false,true},
        [&session](EditorContext&, const Json&) {
            auto& source=narrative::source(session);
            source.splitChapters();
            return source.status();
        }, checkpoint, {false,false,"",false,story::historyScope});
    registry.add({"story.source.reload", 1, object(), false, false, true},
        [&session](EditorContext&, const Json&) {
            auto& source = narrative::source(session);
            source.reload();
            return source.status();
        });
    registry.add({"story.source.watch", 1, object({{"enabled", {{"type", "boolean"}}}}, {"enabled"}), false, false, true},
        [&session](EditorContext&, const Json& args) {
            auto& source = narrative::source(session);
            source.setWatching(args.at("enabled").get<bool>());
            return source.status();
        });
    registry.add({"story.preview.play", 1, object({{"node", text(256)}, {"seconds", seconds}}, {"node"}),
                  false, false, true},
        [&session](EditorContext&, const Json& args) {
            const auto node = args.at("node").get<std::string>();
            const auto at = args.value("seconds", 0.);
            auto& source = narrative::source(session);
            source.synchronize();
            if (source.asset().empty()) session.playDataset(source.preview(node, at));
            else narrative::playDirectorFrom(session, node, at);
            return Json{{"node", node}, {"seconds", at}};
        });

    // The document checks command payloads against the project registry.
    // Additional track fields are validated by the active projection.
    auto key = object({{"time",seconds}},{"time"});
    key["additionalProperties"]=true;
    const Json rectangle={{"type","array"},{"minItems",4},{"maxItems",4},{"items",{{"type","number"}}}};
    auto priorBox=rectangle;
    priorBox["minItems"]=0;
    registry.addSession({"story.layout.edit", 1, object({
            {"role", text(16)}, {"expected", priorBox}, {"value", rectangle}}, {"role", "expected"}),
            false, false, true},
        story::authoringHandler(session,"layout"), checkpoint, {false, false, "", false, story::historyScope});
    const Json factor={{"type","number"},{"minimum",0},{"maximum",4}};
    registry.addSession({"story.layout.style",1,object({
            {"field",text(16)},{"expected",factor},{"value",factor}},{"field","expected","value"}),
            false,false,true},
        story::authoringHandler(session,"style"), checkpoint, {false,false,"",false,story::historyScope});
    const Json choiceIndex={{"type","integer"},{"minimum",0},{"maximum",511}};
    const auto choice=object({
        {"id",text(64)},{"text",text(4096)},{"next",text(256)},{"input",text(96)},{"link",text(64)},
        {"when",Json::object()},{"set",Json::object()}},{"text"});
    registry.addSession({"story.choice.edit",1,object({
            {"node",text(256)},{"action",text(12)},{"index",choiceIndex},{"to",choiceIndex},
            {"value",choice},{"expected",choice},{"destination",choice}},{"node","action","index"}),
            false,false,true},
        story::authoringHandler(session,"choice"),checkpoint,{false,false,"",false,story::historyScope});
    const auto region = object({
        {"id", text(64)}, {"source", text(256)}, {"node", text(256)}, {"layer", text(256)}, {"label", text(256)},
        {"rect", {{"type", "array"}, {"minItems", 4}, {"maxItems", 4}, {"items", {{"type", "number"}}}}},
        {"when", Json::object()}, {"set", Json::object()}}, {"id", "rect"});
    registry.addSession({"story.hotspot.edit", 1, object({
            {"action", text(12)}, {"id", text(64)}, {"expected", region}, {"value", region}}, {"action", "id"}),
            false, false, true},
        story::authoringHandler(session,"hotspot"), checkpoint, {false, false, "", false, story::historyScope});
    registry.addSession({"story.timeline.key", 1, object({
            {"node", text(256)}, {"lane", text(100)}, {"scope", text(256)}, {"actor", text(64)}, {"action", text(16)},
            {"index", {{"type", "integer"}, {"minimum", 0}, {"maximum", 511}}},
            {"time", seconds}, {"expected", key}, {"key", key}},
            {"node", "lane", "action"}), false, false, true},
        story::authoringHandler(session,"timeline"), checkpoint, {false, false, "", false, story::historyScope});
    const Json terms={{"type","object"},{"additionalProperties",true}};
    registry.addSession({"story.node.assign",1,object({
            {"node",text(256)},{"expected",terms},{"value",terms}},{"node","expected","value"}),
            false,false,true},
        story::authoringHandler(session,"assign"),checkpoint,{false,false,"",false,story::historyScope});
    registry.addSession({"story.node.patch", 1, object({
            {"node", text(256)}, {"field", story::lineFieldSchema()}, {"value", Json::object()},
            {"choice", choiceIndex},
            {"actor", text(64)}}, {"node", "field", "value"}), false, false, true},
        story::authoringHandler(session,"patch"), checkpoint, nodeHistory);

    const auto registerMutation = [&](const char* operation, Json properties, Json required) {
        const auto id = std::string("story.node.") + operation;
        registry.addSession({id, 1, object(std::move(properties), std::move(required)), false, false, true},
            story::authoringHandler(session,operation), checkpoint, nodeHistory);
    };
    registerMutation("insert", {
        {"id", text(64)}, {"after", text(256)}, {"chapter", text(64)}, {"fragment", text(64)},
        {"speaker", text(256)}, {"speakerActor", text(64)}, {"text", text(65536)},
        {"preset", text(256)}, {"theme", text(64)}, {"duration", {{"type", "number"}}},
        {"next", text(256)}, {"actors", {{"type", "array"}}}}, {"id"});
    registerMutation("delete", {{"node", text(256)}}, {"node"});
    registerMutation("reorder", {{"node", text(256)}, {"before", text(256)}}, {"node"});
    registerMutation("bind-draft", {{"node", text(256)}, {"draft", text(80)}, {"preset", text(256)}}, {"node", "draft"});
    registry.addSession({"story.node.pose.patch", 1, object({
            {"node", text(256)}, {"actor", text(64)}, {"value", Json::object()}}, {"node", "actor", "value"}), false, false, true},
        story::authoringHandler(session,"pose"), checkpoint, nodeHistory);

    const auto registerCatalogMutation = [&](const char* id, Json properties, Json required) {
        registry.addSession({id, 1, object(std::move(properties), std::move(required)), false, false, true},
            story::authoringHandler(session,id), checkpoint, {false, false, "", false, story::historyScope});
    };
    registry.addSession({"story.cast.instance", 1, object({
        {"source", text(64)}, {"id", text(64)}, {"name", text(256)}, {"expected", terms}, {"tint", text(7)}},
        {"source", "id", "name", "expected"}), false, false, true},
        [&session](EditorContext&, const Json& args) { return narrative::source(session).instantiateCast(args); },
        checkpoint, {false, false, "", false, story::historyScope});
    registerCatalogMutation("story.cast.copy", {
        {"source", text(64)}, {"id", text(64)}, {"name", text(256)}, {"expected", terms},
        {"mapping", {{"type", "object"}, {"additionalProperties", text(64)}}}},
        {"source", "id", "name", "expected", "mapping"});
    registerCatalogMutation("story.cast.stage", {
        {"node", text(256)}, {"action", text(12)}, {"id", text(64)}, {"from", text(64)},
        {"expected", {{"type", "array"}, {"maxItems", 128}}}, {"expression", text(64)},
        {"offset", {{"type", "array"}, {"minItems", 2}, {"maxItems", 2}, {"items", {{"type", "number"}}}}}},
        {"node", "action", "id", "expected"});
    registerCatalogMutation("cast-add", {{"id", text(64)}, {"actor", Json::object()}}, {"id", "actor"});
    registerCatalogMutation("cast-patch", {{"id", text(64)}, {"field", text(32)}, {"value", Json::object()}}, {"id", "field", "value"});
    registerCatalogMutation("cast-delete", {{"id", text(64)}}, {"id"});
    registerCatalogMutation("variable-set", {{"id", text(64)}, {"value", Json::object()},
        {"create", {{"type","boolean"}}}, {"expected", Json::object()}}, {"id", "value"});
    registerCatalogMutation("variable-remove", {{"id", text(64)}, {"expected", Json::object()}}, {"id"});
    registerCatalogMutation("skin-patch", {{"field", text(32)}, {"value", Json::object()}}, {"field", "value"});
}
} // namespace azurerender
