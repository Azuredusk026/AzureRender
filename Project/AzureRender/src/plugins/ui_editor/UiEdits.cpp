#include "UiDocument.hpp"
#include "editor/EditorSession.hpp"

namespace azurerender::ui_editor {
namespace {
Json schema(Json fields = Json::object(), Json required = Json::array()) {
    return {{"type", "object"}, {"properties", fields}, {"required", required}};
}
} // namespace

void registerEdits(EditRegistry& registry, EditorSession& session) {
    const Json text{{"type", "string"}}, flag{{"type", "boolean"}};
    const Json key{{"type", "integer"}, {"minimum", 0}, {"maximum", 65535}};
    const Json fields{{"type", "object"}, {"additionalProperties", text}};
    registry.add({"ui.describe", 1, schema()}, [&session](EditorContext&, const Json&) {
        return document(session).describe(true);
    });
    registry.add({"ui.open", 1, schema({{"document", text}, {"create", flag}, {"discard", flag}}, {"document"}),
                  false, false, true}, [&session](EditorContext&, const Json& args) {
        auto& doc = document(session);
        doc.open(args.at("document"), args.value("create", false), args.value("discard", false));
        session.edits().discardSessionHistory("ui-editor");
        return doc.describe();
    });
    registry.add({"ui.save", 1, schema(), false, false, true}, [&session](EditorContext&, const Json&) {
        auto& doc = document(session);
        doc.save();
        session.edits().endContinuousEdit();
        return doc.describe();
    });
    registry.add({"ui.select", 1, schema({{"key", key}, {"id", text}}), false, false, true},
        [&session](EditorContext&, const Json& args) {
            auto& doc = document(session);
            if (!doc.model() || args.contains("key") == args.contains("id"))
                throw EditRejection("Select by key or id in an open UI");
            doc.select(args.contains("id") ? doc.model()->find(args.at("id")) : args.at("key").get<Key>());
            return doc.describe();
        });

    const auto add = [&](std::string id, Json properties, Json required = Json::array()) {
        properties["generation"] = {{"type", "integer"}, {"minimum", 0}};
        const bool mergeable = id == "ui.patch" || id == "ui.rule";
        registry.addSession({id, 1, schema(properties, required), false, false, true},
            [&session, id](EditorContext&, const Json& args) {
                auto& doc = document(session);
                try { doc.apply(id, args); }
                catch (const std::exception& error) { throw EditRejection(error.what()); }
                return doc.describe();
            }, [&session] { return document(session).checkpoint(); },
            {false, mergeable, {}, false, "ui-editor"});
    };
    add("ui.insert", {{"kind", text}, {"parent", key}, {"before", key}}, {"kind"});
    add("ui.move", {{"key", key}, {"parent", key}, {"before", key}}, {"parent"});
    add("ui.remove", {{"key", key}});
    add("ui.patch", {{"key", key}, {"attributes", fields}, {"styles", fields},
                     {"text", {{"type", "string"}, {"maxLength", 65536}}}});
    add("ui.rule", {{"href", text}, {"selector", text}, {"styles", fields}}, {"href", "selector", "styles"});
}
} // namespace azurerender::ui_editor
