#include "plugins/narrative/NarrativeDocument.hpp"
#include "editor/EditorSession.hpp"

namespace azurerender::narrative {
void registerSequenceOperations(EditRegistry& registry, EditorSession& session) {
    using Json = nlohmann::json;
    const auto object = [](Json properties = Json::object(), Json required = Json::array()) {
        return Json{{"type", "object"}, {"properties", properties}, {"required", required}};
    };
    registry.add({"workbench.sequence", 1, object(), false, false, false},
        [&session](EditorContext&, const Json&) { return narrative::sequence(session).describe(); });
    registry.addSession({"workbench.sequence.seek", 1, object({
            {"node", {{"type", "string"}, {"maxLength", 256}}},
            {"origin", {{"type", "string"}, {"maxLength", 256}}},
            {"mesh", {{"type", "boolean"}}}, {"particles", {{"type", "boolean"}}},
            {"originTime", {{"type", "number"}, {"minimum", -1}, {"maximum", 86400}}},
            {"mode", {{"type", "string"}, {"maxLength", 24}}},
            {"rule", {{"type", "string"}, {"maxLength", 1024}}},
            {"seconds", {{"type", "number"}, {"minimum", 0}, {"maximum", 86400}}}}, {"node"}),
            false, false, true},
        [&session](EditorContext&, const Json& args) -> Json {
            auto& sequence = narrative::sequence(session);
            auto cursor = sequence.cursor();
            const auto node = args.at("node").get<std::string>();
            if (node != cursor.id) cursor = {};
            cursor.id = node;
            cursor.seconds = args.value("seconds", 0.);
            cursor.mesh = args.value("mesh", cursor.mesh);
            cursor.particles = args.value("particles", cursor.particles);
            cursor.mode = args.value("mode", cursor.mode);
            cursor.rule = args.value("rule", cursor.rule);
            cursor.origin = args.value("origin", cursor.origin);
            cursor.originTime = args.value("originTime", cursor.originTime);
            try { sequence.seek(cursor); }
            catch (const std::exception& e) { throw EditRejection(e.what()); }
            return {{"node", sequence.cursor().id}, {"seconds", sequence.cursor().seconds}};
        }, [&session] {
            auto& sequence = narrative::sequence(session);
            return [&sequence, before = sequence.cursor()] { sequence.seek(before); };
        // The cursor holds story IDs and times. The source retires this scope
        // on replacement. An asset rescan after our own write must not skip
        // the cursor and accidentally undo the preceding file edit.
        }, {false, true, "node", false, story::historyScope});
}
} // namespace azurerender::narrative
