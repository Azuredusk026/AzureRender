#include "UnityImportPlugin.hpp"
#include "UnityWizard.hpp"
#include "editor/commands/EditorOperationGroups.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include <algorithm>

namespace azurerender::unity_import {
namespace fs = std::filesystem;
Json Wizard::scan(std::string path) {
    if (busy()) throw EditRejection("已有任务在运行");
    if (path.empty() || !fs::u8path(path).is_absolute() || !fs::is_directory(fs::u8path(path)))
        throw EditRejection("请选择 Unity 工程目录");
    source = fs::canonical(fs::u8path(path)).u8string();
    inventory = nullptr;
    scene.clear();
    return start(Json::object());
}

Json Wizard::compile(const Json& options) {
    if (busy() || inventory.is_null()) throw EditRejection("请先完成扫描");
    const auto& scenes = inventory.at("groups").at("scenes");
    const auto selected = options.at("scene").get<std::string>();
    if (std::none_of(scenes.begin(), scenes.end(), [&](const Json& item) { return item.at("path") == selected; }))
        throw EditRejection("场景不在当前扫描清单内");
    scene = selected;
    target = options.at("target").get<std::string>();
    return start(options);
}

Json Wizard::start(const Json& options) {
    job_ = std::make_unique<ImportJob>(fs::u8path(source), options);
    phase_ = options.empty() ? "scan" : "compile";
    id_ = tasks_.add(source, options.value("target", ""), {
        [this] { return job_->progress(); },
        [this] { return job_->ready(); },
        [this] {
            auto result = job_->finish();
            if (!result.is_null()) {
                if (phase_ == "scan") {
                    inventory = std::move(result);
                    const auto& rows = inventory.at("groups").at("scenes");
                    if (!rows.empty()) scene = rows.front().at("path").get<std::string>();
                } else {
                    project = result.at("project").get<std::string>();
                    summary = std::move(result);
                }
            }
            return Json{{"phase", phase_}};
        },
        [this] { job_->cancel(); }, {}
    });
    step = Step::Running;
    state_ = "running";
    error.clear();
    log_.clear();
    project.clear();
    summary = nullptr;
    return {{"task", id_}};
}

void Wizard::cancel(const std::string& task) {
    if (!busy()) throw EditRejection("当前没有运行中的任务");
    if (!task.empty() && task != id_) throw EditRejection("任务编号已失效");
    tasks_.cancel(id_);
    state_ = "cancelling";
}

void Wizard::poll() {
    if (!busy()) return;
    tasks_.poll();
    const auto task = tasks_.report().back();
    if (task.at("state") == "running") return;
    state_ = task.at("state").get<std::string>();
    progress_ = task.at("progress").get<float>();
    log_ = job_->log();
    job_.reset();
    if (state_ == "completed") step = phase_ == "scan" ? Step::Preview : Step::Result;
    else {
        if (state_ == "cancelled") error = "任务已取消，可使用原路径重试";
        step = phase_ == "scan" ? Step::Source : Step::Options;
    }
}

Json Wizard::status(bool details) const {
    Json report{{"task", id_}, {"phase", phase_}, {"state", state_}, {"progress", progress()},
                {"scene", scene}, {"project", project}, {"diagnostic", error}, {"summary", summary}};
    if (details) {
        report["inventory"] = inventory;
        report["log"] = log();
    }
    return report;
}

namespace {
class Plugin final : public IEditorPlugin {
public:
    void install(EditorPluginContext& c) override {
        using editor_commands::schema;
        const editor_commands::ParameterTypes types;
        const Json workers{{"type","integer"},{"minimum",1},{"maximum",6}};
        c.commands.add({"unity.scan",1,schema({{"source",types.text}},{"source"}),false,false,true},
            [this](EditorContext&, const Json& a) { return wizard_.scan(a.at("source")); });
        c.commands.add({"unity.import",1,schema({{"scene",types.text},{"target",types.text},
            {"strict",types.boolean},{"preserve",types.boolean},{"workers",workers},
            {"profiles",types.text},{"runtime",types.text}},{"scene","target"}),false,false,true},
            [this](EditorContext&, const Json& a) { return wizard_.compile(a); });
        c.commands.add({"unity.cancel",1,schema({{"task",types.text}})},
            [this](EditorContext&, const Json& a) { wizard_.cancel(a.value("task","")); return Json(nullptr); });
        c.commands.add({"unity.status",1,schema()},
            [this](EditorContext&, const Json&) { return wizard_.status(true); });
        c.views.endFrame.add("unity-import", [this] { wizard_.poll(); });
        c.views.observations.add("unityImport", [this] { return wizard_.status(); });
        c.panels.registerFactory({"panel.unity-import",1,{"editor.panel"},{}},
            [this,&session=c.session] { return makePanel(session, wizard_); });
    }
    void shutdown() noexcept override { if (wizard_.busy()) wizard_.cancel(); }
private:
    Wizard wizard_;
};
}

void registerPlugin(EditorPluginRegistry& registry) {
    registry.registerFactory({"unity-import",1,{"editor.panel"},{}}, [] { return std::make_unique<Plugin>(); });
}
}
