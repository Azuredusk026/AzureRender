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
}
} // namespace azurerender
