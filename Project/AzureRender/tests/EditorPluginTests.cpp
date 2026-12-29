#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include <fstream>
#include <iostream>

using namespace azurerender;
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
void check(bool ok, const char* what) { if (!ok) throw std::runtime_error(what); }
struct Counter { int count = 0; };
struct Panel final : IEditorPanel {
    std::string_view id() const noexcept override { return "probe"; }
    std::string_view title() const noexcept override { return "Probe"; }
    void draw(PanelContext&) override {}
};
struct Probe final : IEditorPlugin {
    explicit Probe(std::vector<std::string>& log, std::string name)
        : events(log), id(std::move(name)) {}
    void install(EditorPluginContext& ctx) override {
        events.push_back("+" + id);
        if (id == "extra") return;
        ctx.panels.registerFactory({"panel.probe"}, [] { return std::make_unique<Panel>(); });
        ctx.assets.add({"probe", "Probe", "probe.add"});
        ctx.overlays.add("probe", "Probe", [](const auto&) { return std::vector<ViewportOverlayLine>{}; });
        ctx.overlays.addCanvas("probe", [](const EditorViewportCanvas&) {});
        ctx.documents.add<Counter>([](EditorContext&, EditService&) { return std::make_shared<Counter>(); });
        ctx.diagnostics.add("probe", [](EditorContext&) { return Json{{"valid", true}}; });
        ctx.commands.add({"probe.add", 1, {{"type","object"}}},
            [&session=ctx.session, step=ctx.config.value("step", 1)](EditorContext&, const Json&) -> Json {
                return session.documentService<Counter>().count += step;
            });
        if (ctx.config.value("fail", false)) throw std::runtime_error("probe installation failure");
    }
    void shutdown() noexcept override { events.push_back("-" + id); }
    std::vector<std::string>& events;
    std::string id;
};

std::shared_ptr<EditorContext> project(const fs::path& root, const char* name, const Json& plugins) {
    Project::create(root / name, name);
    const auto file = root / name / "project.azureproject";
    auto doc = Json::parse(std::ifstream(file));
    if (!plugins.is_null()) doc["plugins"] = plugins;
    std::ofstream(file) << doc.dump(2);
    return EditorContext::openProject(file);
}

void exercise(const fs::path& root) {
    std::vector<std::string> log;
    EditorPluginRegistry catalog;
    for (std::string id : {"probe", "extra"}) {
        ExtensionDescriptor entry{id};
        if (id == "extra") entry.dependencies = {"probe"};
        catalog.registerFactory(entry, [&, id] { return std::make_unique<Probe>(log, id); });
    }
    const auto on = Json::parse(R"(["extra",{"id":"probe","config":{"step":3}}])");
    auto primary = project(root, "primary", on);
    auto disabled = project(root, "disabled", Json::parse(R"([{"id":"probe","enabled":false}])"));
    auto blank = project(root, "blank", nullptr);
    const auto active = [](EditorSession& s) {
        return s.workspace().snapshot()["panels"].contains("probe") && s.viewportOverlays().contains("probe")
            && s.edits().registry().find("probe.add") && s.plugins().panels().size() == 1;
    };
    EditorSession session(blank, catalog);
    session.setRecentProjectsPath(root / "recent.json");
    auto change = [&](auto to) {
        session.requestProject(to);
        session.pollTasks();
    };
    check(log.empty() && !active(session), "Default editor created a plugin");
    change(primary);
    check(active(session) && log == std::vector<std::string>{"+probe", "+extra"}, "Dependency order");
    check(session.edit("probe.add").value == 3 && session.edit("probe.add").value == 6, "Document service");
    check(session.assetEditors().open("probe","ref").at("operation") == "probe.add", "Asset extension");
    check(session.edit("diagnostic.provider", {{"id","probe"}}).value.at("valid") == true, "Diagnostic extension");
    check(session.edit("plugin.describe").value.at("active") == Json::array({"probe","extra"}), "Plugin list");
    int count = 0;
    for (const auto* invalid : {R"(["unknown"])", R"(["probe","probe"])", R"(["extra"])",
            R"([{"id":"probe","enabled":0}])", R"([{"id":"probe","invalid":1}])", R"({"probe":1})",
            R"([{"id":"probe","config":{"fail":true}}])"}) {
        const auto candidate = project(root, ("invalid" + std::to_string(++count)).c_str(), Json::parse(invalid));
        change(candidate);
        check(&session.context()==primary.get() && active(session) && session.documentService<Counter>().count==6,
              "Invalid candidate replaced the active session");
    }
    check(log == std::vector<std::string>{"+probe","+extra","+probe","-probe"}, "Partial install not unwound");
    auto old = session.documents().at(primary->documentId()).edits;
    const auto projectFile = primary->project().file;
    std::weak_ptr<EditorContext> lease = primary;
    primary.reset();
    change(disabled);
    check(!lease.expired(), "Retained service lost its document");
    check(!old->current("probe.add") && !old->current("plugin.describe"), "Detached service still executed");
    old.reset();
    check(lease.expired(), "Detached document leaked");
    check(log == std::vector<std::string>{"+probe","+extra","+probe","-probe","-extra","-probe"}, "Reverse shutdown");
    check(!session.workspace().snapshot()["panels"].contains("probe") && !session.viewportOverlays().contains("probe")
          && !session.edits().registry().find("probe.add") && session.plugins().panels().empty(), "Plugin leaked");
    bool missing = false;
    try { session.documentService<Counter>(); } catch (const std::exception&) { missing = true; }
    check(missing && !session.edit("diagnostic.provider", {{"id","probe"}}), "Inactive provider");
    change(EditorContext::openProject(projectFile));
    check(active(session) && session.edit("probe.add").value == 3, "Stale state after remount");
}
}
int main() try {
    const auto root = fs::temp_directory_path() / ("editor-plugins-" + newDocumentIdentity());
    exercise(root);
    fs::remove_all(root);
    std::cout << "Editor plugin activation, services, rollback and teardown passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
