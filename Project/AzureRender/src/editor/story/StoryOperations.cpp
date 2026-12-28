#include "editor/story/StoryOperations.hpp"

#include "editor/EditorSession.hpp"
#include "editor/commands/EditRegistry.hpp"
#include "editor/story/StoryAuthoring.hpp"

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
    registry.add({"story.describe", 1, object(), false, false, false},
        [](EditorContext& context, const Json&) { return story::describeSource(context); });

    const auto checkpoint = [&session] { return story::checkpoint(session.context()); };
    registry.addSession({"story.node.patch", 1, object({
            {"node", text(256)}, {"field", text(32)}, {"value", Json::object()},
            {"choice", {{"type", "integer"}, {"minimum", 0}, {"maximum", 3}}},
            {"actor", text(64)}}, {"node", "field", "value"}), false, false, true},
        [&session](EditorContext& context, const Json& parameters) {
            return story::patchNode(context, session.workbenchPresets(), parameters);
        }, checkpoint, {true, true, "node"});

    const auto registerMutation = [&](const char* id, Json properties, Json required) {
        registry.addSession({id, 1, object(std::move(properties), std::move(required)), false, false, true},
            [&session, id](EditorContext& context, const Json& parameters) {
                auto request = parameters;
                if (std::string(id) == "story.node.insert") request["operation"] = "insert";
                else if (std::string(id) == "story.node.delete") request["operation"] = "delete";
                else if (std::string(id) == "story.node.reorder") request["operation"] = "reorder";
                else if (std::string(id) == "story.node.bind-draft") request["operation"] = "bind-draft";
                return story::patchNode(context, session.workbenchPresets(), request);
            }, checkpoint, {true, true, "node"});
    };
    registerMutation("story.node.insert", {
        {"id", text(64)}, {"after", text(256)}, {"chapter", text(64)}, {"fragment", text(64)},
        {"speaker", text(256)}, {"speakerActor", text(64)}, {"text", text(65536)},
        {"preset", text(256)}, {"theme", text(64)}, {"duration", {{"type", "number"}}},
        {"next", text(256)}, {"actors", {{"type", "array"}}}}, {"id"});
    registerMutation("story.node.delete", {{"node", text(256)}}, {"node"});
    registerMutation("story.node.reorder", {{"node", text(256)}, {"before", text(256)}}, {"node"});
    registerMutation("story.node.bind-draft", {{"node", text(256)}, {"draft", text(80)}, {"preset", text(256)}}, {"node", "draft"});
    registry.addSession({"story.node.pose.patch", 1, object({
            {"node", text(256)}, {"actor", text(64)}, {"value", Json::object()}}, {"node", "actor", "value"}), false, false, true},
        [&session](EditorContext& context, const Json& parameters) {
            auto request = parameters; request["field"] = "pose";
            return story::patchNode(context, session.workbenchPresets(), request);
        }, checkpoint, {true, true, "node"});

    const auto registerCatalogMutation = [&](const char* id, Json properties, Json required) {
        registry.addSession({id, 1, object(std::move(properties), std::move(required)), false, false, true},
            [&session, id](EditorContext& context, const Json& parameters) {
                auto request = parameters;
                request["operation"] = id;
                return story::patchNode(context, session.workbenchPresets(), request);
            }, checkpoint, {false, false, ""});
    };
    registerCatalogMutation("cast-add", {{"id", text(64)}, {"actor", Json::object()}}, {"id", "actor"});
    registerCatalogMutation("cast-patch", {{"id", text(64)}, {"field", text(32)}, {"value", Json::object()}}, {"id", "field", "value"});
    registerCatalogMutation("cast-delete", {{"id", text(64)}}, {"id"});
    registerCatalogMutation("variable-set", {{"id", text(64)}, {"value", Json::object()}}, {"id", "value"});
    registerCatalogMutation("variable-remove", {{"id", text(64)}}, {"id"});
    registerCatalogMutation("skin-patch", {{"field", text(32)}, {"value", Json::object()}}, {"field", "value"});
}
} // namespace azurerender
