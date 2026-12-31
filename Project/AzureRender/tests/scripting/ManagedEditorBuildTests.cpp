#include "ManagedBuildFixture.hpp"
#include "editor/EditorSession.hpp"
#include "runtime/AssetTypeRegistry.hpp"
#include "scripting/dotnet/ManagedScriptRuntime.hpp"
#include <cstdlib>

using namespace managed_tests;

namespace {
void command(EditorSession& editor, EditorCommand action) {
    if (!editor.execute(action)) throw std::runtime_error("Editor command rejected: " + editor.lastError());
}

Json edit(EditorSession& editor, const char* name, Json parameters) {
    auto result = editor.edit(name, std::move(parameters));
    if (!result) throw std::runtime_error(std::string(name) + ": " + result.diagnostics.dump());
    return result.value;
}
} // namespace

int main(int argc, char** argv) try {
    Fixture files(argc, argv);
    auto project = Json::parse(read(files.projectFile));
    project["startupScene"] = "assets:/live.azurelevel";
    write(files.projectFile, project.dump());
    write(files.root / "assets/live.azurelevel", R"({"schemaVersion":1,"id":"live","sceneType":"sample",
        "resources":[],"nodes":[{"id":"owner","components":{}}]})");
    auto context = EditorContext::openProject(files.projectFile);
    EditorSession editor(context);
    const auto access = [&] {
        return ManagedBuildAccess{editor.playing(), editor.building(), context->importing() || editor.reimporting()};
    };

    // The editor's edit-mode host can exist before the first script runtime.
    // Diagnostics go straight into the store used by diagnostic.query/reveal.
    ManagedBuildHost host{access, [&] {
        if (auto* scripts = editor.scripts()) scripts->reloadChanged();
    }, &editor.diagnostics(), context->documentId()};

    const auto broken = files.root / "missing/Azure.ScriptCompiler.dll";
    auto log = broken;
    log.replace_extension(".errors");
    const auto* sdkProject = std::getenv("AZURE_TEST_MSBUILD_PROJECT");
    require(sdkProject != nullptr, "Run through the SDK fixture");
    auto input = fs::u8path(sdkProject);
    input.replace_extension(".errors");
    write(log, read(input) + "\n" + files.source.u8string() + "(12,4): error CS1002: ; expected\n");
    {
        auto options = files.options;
        options.compiler = broken;
        ManagedBuildCoordinator sdk(context->assets(), options, host);
        until(sdk, [&] { sdk.poll(); }, [&] { return sdk.status().rejected > 0; }, "Missing SDK file diagnostics");
        for (const auto& issue : sdk.problems()) std::cout << issue.describe().dump() << '\n';
        require(sdk.problems().size() >= 2 && sdk.problems().back().code == "CS1002" &&
                sdk.problems().back().line == 12 && sdk.problems().front().code == "MSB4019" &&
                sdk.problems().front().line == 2 &&
                fs::equivalent(fs::u8path(sdk.problems().front().path), fs::u8path(sdkProject)),
                "SDK logger lost MSBuild file or code");
    }

    ManagedBuildCoordinator builds(context->assets(), files.options, std::move(host));
    const auto pump = [&] {
        editor.pollTasks();
        builds.poll();
    };
    until(builds, pump, [&] { return builds.status().ready; }, "Editor did not start watching");
    require(builds.status().builds == 0, "Empty project must not publish a DLL");
    edit(editor, "script.template", {{"backend", "coreclr"}, {"path", "assets:/Live.cs"}});
    until(builds, pump, [&] { return builds.status().published == 1; }, "New template was not compiled");
    const auto id = context->assets().idForPath("assets:/Live.azscript");
    const auto& types = assetTypeRegistry();
    require(types.matches(files.manifest, {"script"}) && types.matches("script.lua", {"script"}) &&
            !types.matches(files.source, {"script"}) && !types.matches(files.assembly, {"script"}) &&
            types.matches(files.source, {"managed-script"}) && types.matches(files.assembly, {"managed-script"}),
            "Runnable script references must exclude C# source and backing libraries");
    edit(editor, "script.attach", {{"node", "owner"}, {"asset", id}});
    require(context->componentData("owner", "azure.script").at("asset") == id, "Attach lost asset identity");
    command(editor, EditorCommand::Save);
    files.edit("17");
    until(builds, pump, [&] { return builds.status().published == 2; }, "Template edit was not compiled");
    command(editor, EditorCommand::Play);
    const auto running = [&](int expected) {
        editor.advance(0.05);
        require(editor.scripts() && editor.scripts()->errors().empty() && editor.scripts()->activeCount() == 1,
                "CoreCLR preview did not load one script");
        auto* guarded = dynamic_cast<ManagedScriptRuntime&>(*editor.scripts()).autoBuild();
        require(guarded && guarded->status().paused && !guarded->status().builds,
                "The development switch did not enforce read-only playback");
        auto& runtime = *editor.runtime();
        const auto* transform = runtime.world().tryGet<ecs::TransformComponent>(runtime.entity("owner"));
        require(transform && transform->translation[0] == expected, "Preview loaded the wrong compiled behaviour");
    };
    running(17);
    const auto old = read(files.assembly);
    files.edit("18");
    pumpFor(pump);
    files.edit("19");
    pumpFor(pump);
    require(builds.status().paused && builds.status().builds == 2 && old == read(files.assembly),
            "Play must freeze edit-mode compilation");
    running(17);
    command(editor, EditorCommand::Stop);
    until(builds, pump, [&] { return builds.status().published == 3; }, "Stop did not resume pending saves");
    require(builds.status().builds == 3, "Two saves during Play must trigger one build");
    files.edit("");
    until(builds, pump, [&] { return builds.status().rejected == 1; }, "Editor missed an invalid edit");
    const auto issues = edit(editor, "diagnostic.query", {{"source", "script.compile"}, {"code", "CS1525"},
                             {"document", context->documentId()}}).at("entries");
    require(issues.size() == 1 && issues.at(0).at("line") == 5 &&
            fs::equivalent(fs::u8path(issues.at(0).at("path").get<std::string>()), files.source),
            "Missing compiler location in editor");
    edit(editor, "diagnostic.reveal", {{"id", issues.at(0).at("id")}});
    pump(); // Reveal queues document activation for the next editor tick.
    require(editor.consumeAssetReveal() == "assets:/Live.cs", "Editor could not reveal the failing script");
    command(editor, EditorCommand::Play);
    running(19);
    command(editor, EditorCommand::Stop);
    files.edit("27");
    until(builds, pump, [&] { return builds.status().published == 4; }, "Editor did not recover");
    require(builds.diagnostics().query().at("entries").empty() &&
            context->assets().idForPath("assets:/Live.azscript") == id, "Repair left stale diagnostics or changed UUID");
    command(editor, EditorCommand::Play);
    running(27);
    command(editor, EditorCommand::Stop);
    const auto external = files.root / "assets/external/New.cs";
    write(external, "using Azure.Engine;\npublic sealed class New : ScriptBehaviour { public int X = ; }\n");
    until(builds, pump, [&] { return builds.status().rejected == 2; }, "Missed a new invalid source");
    const auto asset = context->assets().idForPath("assets:/external/New.cs");
    const auto next = edit(editor, "diagnostic.query", {{"code", "CS1525"}}).at("entries").back();
    edit(editor, "diagnostic.reveal", {{"id", next.at("id")}});
    pump();
    require(editor.consumeAssetReveal() == "assets:/external/New.cs" && next.at("line") == 2 &&
            !fs::exists(files.root / "assets/external/New.azscript"), "New invalid source is not revealable");
    write(external, "using Azure.Engine;\nnamespace ProjectScripts;\npublic sealed class New : ScriptBehaviour {}\n");
    until(builds, pump, [&] { return builds.status().published == 5; }, "New script recovery failed");
    require(builds.problems().empty() && context->assets().idForPath("assets:/external/New.cs") == asset &&
            fs::is_regular_file(files.root / "assets/external/New.azscript"), "New script lost its identity");
    std::cout << "template=1 attach=1 published=5 rejected=2 coalesced=2->1 activeIssues=0 "
                 "preview=17,17,19,27 reveal=Live.cs:5 CS1525 sdk=MSB4019\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
