#include "editor/workbench/WorkbenchPresetService.hpp"

#include "editor/EditorSession.hpp"
#include "editor/story/StorySourceSession.hpp"
#include "editor/commands/EditRegistry.hpp"
#include <utility>

namespace azurerender {
void registerWorkbenchPresetOperations(EditRegistry& registry, EditorSession& session) {
    using Json = nlohmann::json;
    const auto object = [](Json properties = Json::object(), Json required = Json::array()) {
        return Json{{"type", "object"}, {"properties", properties}, {"required", required}};
    };
    const Json name = {{"type", "string"}, {"maxLength", WorkbenchPresetService::maxNameBytes}};
    const auto named = object({{"name", name}}, {"name"});
    const auto checkpoint = [&session] { return session.workbenchPresets().checkpoint(); };
    const auto diskCheckpoint = [&session] {
        return session.workbenchPresets().diskCheckpoint(session.context());
    };

    registry.add({"workbench.describe", 1, object(), false, false, false},
        [&session](EditorContext& context, const Json&) {
            return session.workbenchPresets().describe(context, true);
        });
    registry.add({"workbench.sequence", 1, object(), false, false, false},
        [&session](EditorContext&, const Json&) { return session.workbenchPresets().sequence().describe(); });
    registry.addSession({"workbench.post.view", 1,
            object({{"view", {{"type", "string"}, {"maxLength", 16}}}}, {"view"}), false, false, true},
        [&session](EditorContext&, const Json& args) {
            const auto view = args.at("view").get<std::string>();
            if (view != "output" && view != "scene" && view != "bloom" && view != "tone" && view != "preLut")
                throw EditRejection("Unknown post-process view");
            session.workbenchPresets().postView_ = view;
            return args;
        }, checkpoint);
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
            auto& sequence = session.workbenchPresets().sequence();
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
            auto& sequence = session.workbenchPresets().sequence();
            return [&sequence, before = sequence.cursor()] { sequence.seek(before); };
        }, {true, true, "node", false, story::historyScope});
    registry.addSession({"workbench.preview", 1,
                         object({{"values", WorkbenchPresetService::valueSchema()},
                                 {"release", {{"type", "string"}, {"maxLength", 128}}}}), false, false, true},
        [&session](EditorContext& context, const Json& args) {
            auto& service = session.workbenchPresets();
            if (args.contains("release") == args.contains("values"))
                throw EditRejection("Specify preview values or one override to release");
            if (args.contains("release")) service.releaseOverride(args.at("release").get<std::string>());
            else service.preview(args.at("values"));
            return service.describe(context, false);
        }, checkpoint);
    registry.addSession({"workbench.reset", 1, object(), false, false, true},
        [&session](EditorContext& context, const Json&) {
            auto& service = session.workbenchPresets();
            service.overlay_.reset();
            service.postView_ = "output";
            return service.describe(context, false);
        }, checkpoint);
    registry.addSession({"workbench.draft.name", 1, named, false, false, true},
        [&session](EditorContext&, const Json& args) -> Json {
            session.workbenchPresets().setName(args.at("name").get<std::string>());
            return args.at("name");
        }, checkpoint);
    registry.addSession({"workbench.draft.reload", 1, object(), false, false, true},
        [&session](EditorContext& context, const Json&) {
            auto& service = session.workbenchPresets();
            service.reload(context);
            return service.describe(context, true);
        }, [&session] {
            auto& service = session.workbenchPresets();
            return [&service, library = service.library_, error = service.loadError_] {
                service.library_ = library;
                service.loadError_ = error;
            };
        });
    registry.addSession({"workbench.draft.save", 1,
                         object({{"name", name}, {"replace", {{"type", "boolean"}}}}, {"name"}), false, false, true},
        [&session](EditorContext& context, const Json& args) {
            auto& service = session.workbenchPresets();
            service.changeDraft(context, args.at("name").get<std::string>(), false, args.value("replace", false));
            return service.describe(context, true);
        }, diskCheckpoint);
    registry.addSession({"workbench.draft.delete", 1, named, false, false, true},
        [&session](EditorContext& context, const Json& args) {
            auto& service = session.workbenchPresets();
            service.changeDraft(context, args.at("name").get<std::string>(), true, false);
            return service.describe(context, true);
        }, diskCheckpoint);
    registry.addSession({"workbench.draft.apply", 1, named, false, false, true},
        [&session](EditorContext& context, const Json& args) {
            auto& service = session.workbenchPresets();
            service.applyDraft(context, args.at("name").get<std::string>());
            return service.describe(context, false);
        }, checkpoint);
    registry.add({"workbench.apply-to-level", 1, object(), true, true, true},
        [&session](EditorContext& candidate, const Json&) -> Json {
            const auto& service = session.workbenchPresets();
            if (!service.active()) throw EditRejection("There are no preview overrides to apply");
            auto settings = candidate.renderSettings();
            service.apply(settings);
            validateRenderSettings(settings);
            candidate.beginEdit();
            candidate.renderSettings() = std::move(settings);
            return {{"applied", true}};
        });
}
}  // namespace azurerender
