#include "editor/animation/AnimationOperations.hpp"
#include "editor/workbench/WorkbenchPresetFiles.hpp"
#include <utility>

namespace azurerender {
namespace {
using Json = nlohmann::json;
using Files = WorkbenchPresetFiles;

Json schema(Json properties = Json::object(), Json required = Json::array()) {
    return {{"type", "object"}, {"properties", std::move(properties)}, {"required", std::move(required)}};
}

Json morphReport(EditorSession& session, const std::string& node) {
    const auto view = inspectAnimation(session, node);
    auto targets = Json::array();
    for (const auto& target : view.targets)
        targets.push_back({{"index", targets.size()}, {"name", target.name}, {"owner", target.owner},
                           {"slot", target.slot}, {"weight", target.weight}});
    const auto& form = session.animations().form();
    const auto preview = session.animations().previewPose(node);
    return {{"node", node}, {"active", view.active}, {"time", view.time}, {"fps", view.fps},
            {"frame", view.frame}, {"total", view.total}, {"search", form.search}, {"name", form.name},
            {"exported", form.exported}, {"preview", preview ? preview->id : ""}, {"targets", std::move(targets)}};
}

std::string expressionFile(const Json& args) {
    const auto name = args.at("name").get<std::string>();
    if (name.empty() || name.size() > 40 || name.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
        throw EditRejection("Use 1-40 letters, digits, hyphens or underscores for the pose name");
    return "expression-" + name + ".json";
}

std::string expressionBytes(EditorSession& session, const Json& args) {
    const auto node = args.at("node").get<std::string>();
    const auto source = animationPreviewSource(session, node);
    const auto preset = session.animations().expression(session.context(), node, args.at("name").get<std::string>(),
                                                       source ? &*source : nullptr);
    return preset.dump(2) + "\n";
}
}  // namespace

void registerAnimationOperations(EditRegistry& registry, EditorSession& session) {
    const Json text = {{"type", "string"}}, number = {{"type", "number"}}, boolean = {{"type", "boolean"}};
    const Json fps = {{"type", "integer"}, {"minimum", 24}, {"maximum", 60}};
    const Json index = {{"type", "integer"}, {"minimum", 0}, {"maximum", kMorphTargetBudget - 1}};
    const Json weight = {{"type", "number"}, {"minimum", 0}, {"maximum", 1}};
    const Json frames = {{"type", "integer"}, {"minimum", -1}, {"maximum", 1}};
    const Json poseName = {{"type", "string"}, {"maxLength", 40}};
    const auto nodeOnly = schema({{"node", text}}, {"node"});
    const auto seekSchema = schema({{"node", text}, {"state", text}, {"time", number},
                                    {"previous", text}, {"crossfade", number}}, {"node", "time"});

    SessionHistoryPolicy trackHistory;
    trackHistory.assetBound = true;
    trackHistory.targetField = "node";
    const auto checkpoint = [&session](const Json& args) {
        const auto id = session.context().documentId();
        auto restore = session.animations().checkpoint(session.context(), args.value("node", std::string()));
        return [&session, id, restore = std::move(restore)] {
            auto& document = session.documents().at(id);
            restore(document.animations, *document.context);
        };
    };
    const auto formCheckpoint = [&session] {
        return [&session, id = session.context().documentId(), form = session.animations().form()] {
            session.documents().at(id).animations.form() = form;
        };
    };

    registry.add({"animation.describe", 1, schema(), false, false, false},
        [&session](EditorContext&, const Json&) { return session.animations().describe(); });
    registry.add({"animation.sample", 1, seekSchema, false, false, false},
        [](EditorContext& context, const Json& a) -> Json {
            const auto node = a.at("node").get<std::string>();
            return {{node, AnimationPreviewService::sample(context, node, a.value("state", std::string()),
                         a.at("time"), a.value("previous", std::string()), a.value("crossfade", 0.))}};
        });
    registry.add({"animation.morph.describe", 1, nodeOnly, false, false, false},
        [&session](EditorContext&, const Json& a) { return morphReport(session, a.at("node")); });

    using Operation = std::function<void(AnimationPreviewService&, EditorContext&, const std::string&, const Json&)>;
    const auto timeline = [&](const char* command, Json params, Operation apply, bool prepare = true) {
        registry.addSession({command, 1, std::move(params), false, false, true},
            [&session, prepare, apply = std::move(apply)](EditorContext& context, const Json& a) {
                const auto node = a.at("node").get<std::string>();
                auto& service = session.animations();
                if (prepare) {
                    const auto source = animationPreviewSource(session, node);
                    service.prepare(context, node, source ? &*source : nullptr);
                }
                apply(service, context, node, a);
                return service.describe();
            }, checkpoint, trackHistory);
    };
    timeline("animation.seek", seekSchema,
        [](auto& service, auto& c, const auto& node, const Json& a) {
            service.seek(c, node, a.value("state", std::string()), a.at("time"),
                         a.value("previous", std::string()), a.value("crossfade", 0.));
        }, false);
    timeline("animation.configure", schema({{"node", text}, {"speed", number}, {"loop", boolean}}, {"node", "speed", "loop"}),
        [](auto& service, auto& c, const auto& node, const Json& a) {
            service.configure(c, node, a.at("speed"), a.at("loop"));
        });
    timeline("animation.play", nodeOnly,
        [](auto& service, auto& c, const auto& node, const Json&) { service.play(c, node); });
    timeline("animation.pause", nodeOnly,
        [](auto& service, auto&, const auto& node, const Json&) { service.pause(node); }, false);
    auto clearHistory = trackHistory;
    clearHistory.mergeable = false;
    registry.addSession({"animation.clear", 1, schema({{"node", text}}), false, false, true},
        [&session](EditorContext& c, const Json& a) -> Json {
            const auto node = a.value("node", std::string());
            session.animations().clear(node);
            if (node.empty() || (c.animationPreview() && c.animationPreview()->node == node))
                c.clearAnimationPreview();
            return nullptr;
        }, checkpoint, clearHistory);

    timeline("animation.fps", schema({{"node", text}, {"fps", fps}}, {"node", "fps"}),
        [](auto& service, auto& c, const auto& node, const Json& a) { service.setFps(c, node, a.at("fps")); });
    timeline("animation.step", schema({{"node", text}, {"frames", frames}}, {"node", "frames"}),
        [](auto& service, auto& c, const auto& node, const Json& a) { service.step(c, node, a.at("frames")); });
    timeline("animation.reset", nodeOnly,
        [](auto& service, auto& c, const auto& node, const Json&) { service.reset(c, node); });
    timeline("animation.morph.preview", schema({{"node", text}, {"index", index}, {"weight", weight}},
                                                {"node", "index", "weight"}),
        [](auto& service, auto& c, const auto& node, const Json& a) {
            service.setMorph(c, node, a.at("index"), a.at("weight"));
        });
    timeline("animation.morph.reset", nodeOnly,
        [](auto& service, auto& c, const auto& node, const Json&) { service.resetMorphs(c, node); });

    registry.addSession({"animation.expression.preview", 1,
                         schema({{"node", text}, {"name", poseName}}, {"node"}), false, false, true},
        [&session](EditorContext& context, const Json& a) -> Json {
            const auto node = a.at("node").get<std::string>();
            AnimationPreviewService::PreviewPose pose;
            if (a.contains("name")) {
                const auto bytes = Files::read(context, expressionFile(a));
                if (!bytes) throw EditRejection("Expression preset not found");
                pose = std::make_shared<const ExpressionPose>(expressionPoseFromJson(Json::parse(*bytes)));
                if (pose->id != a.at("name").get<std::string>()) throw EditRejection("Expression preset name mismatch");
            }
            const auto source = animationPreviewSource(session, node);
            session.animations().setPreviewPose(context, node, pose, source ? &*source : nullptr);
            return pose ? pose->id : "";
        }, checkpoint, trackHistory);

    registry.addSession({"animation.morph.search", 1,
                         schema({{"query", {{"type", "string"}, {"maxLength", 255}}}}, {"query"}), false, false, true},
        [&session](EditorContext&, const Json& a) -> Json {
            return session.animations().form().search = a.at("query").get<std::string>();
        }, formCheckpoint);
    registry.addSession({"animation.expression.name", 1, schema({{"name", poseName}}, {"name"}), false, false, true},
        [&session](EditorContext&, const Json& a) -> Json {
            auto& form = session.animations().form();
            form.exported.clear();
            return form.name = a.at("name").get<std::string>();
        }, formCheckpoint);

    // Undo may only remove the bytes created by this operation. Redo must never
    // replace edits made by another tool after the export was undone.
    SessionHistoryPolicy exportHistory;
    exportHistory.mergeable = false;
    registry.addSession({"animation.expression.save", 1,
                         schema({{"node", text}, {"name", poseName}}, {"node", "name"}), false, false, true},
        [&session](EditorContext& context, const Json& a) -> Json {
            const auto file = expressionFile(a);
            auto next = session.animations().form();
            next.exportBytes = std::make_shared<const std::string>(expressionBytes(session, a));
            next.exported = "config/" + file;
            ++next.exportSerial;
            Json receipt = {{"path", next.exported}, {"preset", Json::parse(*next.exportBytes)}};
            Files::replace(context, file, std::nullopt, *next.exportBytes);
            session.animations().form() = std::move(next);
            return receipt;
        },
        [&session](const Json& a) {
            const auto file = expressionFile(a);
            return [&session, id = session.context().documentId(), file, form = session.animations().form()] {
                auto& document = session.documents().at(id);
                auto& current = document.animations.form();
                // A failed creation published no receipt and owns no bytes on disk.
                if (current.exportSerial == form.exportSerial) return;
                auto restored = form;
                if (current.exportSerial == form.exportSerial + 1 && current.exportBytes &&
                    current.exported == "config/" + file)
                    Files::replace(*document.context, file, *current.exportBytes, std::nullopt);
                else if (form.exportSerial == current.exportSerial + 1 && form.exportBytes &&
                         form.exported == "config/" + file)
                    Files::replace(*document.context, file, std::nullopt, *form.exportBytes);
                else throw EditRejection("Expression export history no longer matches this file");
                current = std::move(restored);
            };
        }, exportHistory);
}

}  // namespace azurerender
