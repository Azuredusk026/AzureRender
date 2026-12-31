#include "ManagedBuildFixture.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#include "scripting/ScriptHostSession.hpp"
#include "scripting/dotnet/ManagedModule.hpp"
#include "scripting/dotnet/ManagedScriptRuntime.hpp"
#include <future>

using namespace managed_tests;

int main(int argc, char** argv) try {
    Fixture files(argc, argv);
    files.edit("13");
    write(files.root / "support/Helper.cs", "internal static class Helper { public const int Value = 23; }\n");
    write(files.root / "obj/ignored.cs", "not valid C#");
    const auto project = Project::load(files.projectFile);
    AssetDatabase assets(project);
    assets.refresh();
    RuntimeLifecycle runtime;
    SceneDocument scene;
    SceneNode node;
    node.id = "hero";
    scene.nodes.push_back(node);
    runtime.loadScene(scene);
    runtime.start();
    GameRuntime game(runtime, application::systems(), application::legacyConfiguration());
    const auto entity = runtime.entity("hero");
    const auto x = [&] { return runtime.world().tryGet<ecs::TransformComponent>(entity)->translation[0]; };
    auto runtimeScripts = application::scripts(project, runtime, game, assets);
    auto& scripts = dynamic_cast<ManagedScriptRuntime&>(*runtimeScripts);
    require(!scripts.autoBuild(), "Disabled auto-build must not start a compiler");
    ManagedBuildAccess access;
    DiagnosticStore history;
    int callbacks = 0;
    scripts.configureAutoBuild(files.options, {[&] { return access; }, [&] {
        ++callbacks;
        require(!scripts.pollBuild(), "Reentrant poll scheduled a second publication");
    }, &history, "document-live"});
    auto& builds = *scripts.autoBuild();
    const auto& status = builds.status();
    const auto pump = [&] { scripts.fixedStep(0.016); };
    const auto published = [&](std::uint64_t count) {
        until(builds, pump, [&] { return status.published >= count; }, "Timed out waiting for a publication");
        require(status.published == count && callbacks == count && status.reentries == count, "Duplicate publication");
        require(builds.problems().empty() && scripts.diagnostics().empty(), "Successful build retained errors");
    };
    require(std::async(std::launch::async, [&] {
        try { builds.poll(); } catch (const std::logic_error&) { return true; }
        return false;
    }).get(), "Cross-thread publication must be rejected");
    published(1);
    const double first = status.compileMs;
    require(status.newManifests == 1 && status.parsed == 2 && status.sources == 2, "Wrong initial source set");
    const auto manifest = read(files.manifest);
    require(Json::parse(manifest).at("type") == "ProjectScripts.Live" &&
            !assets.idForPath("assets:/Live.azscript").empty(), "Manifest is not attachable by identity");
    runtime.world().addComponent(entity, game::Script{"assets:/Live.azscript", true});
    pump();
    require(x() == 13 && scripts.activeCount() == 1, "First behaviour did not execute");
    const auto originalBinary = read(files.assembly);
    files.edit("Helper.Value");
    published(2);
    const auto second = status.compileMs;
    const auto good = read(files.assembly);
    require(status.parsed == 1 && status.sources == 2 && status.newManifests == 0 && x() == 23 &&
            good != originalBinary && read(files.manifest) == manifest, "Incremental change did not activate");
    files.edit("");
    until(builds, pump, [&] { return status.rejected == 1; }, "Missing Roslyn diagnostics");
    const auto issue = builds.diagnostics().query().at("entries").at(0);
    std::cout << issue.dump() << '\n';
    require(issue.at("code") == "CS1525" && issue.at("line") == 5, "Wrong Roslyn diagnostic or line");
    require(fs::equivalent(fs::u8path(issue.at("path").get<std::string>()), files.source),
            "Roslyn diagnostic points to the wrong file");
    require(issue.at("asset") == "assets:/Live.cs" && issue.at("document") == "document-live" &&
            scripts.diagnostics().size() == 1, "Missing runtime diagnostic or asset reference");
    runtime.world().tryGet<ecs::TransformComponent>(entity)->translation[0] = 0;
    pumpFor(pump);
    require(status.builds == 3 && x() == 23 && scripts.activeCount() == 1 && good == read(files.assembly) &&
            manifest == read(files.manifest), "A failed build replaced an active DLL, manifest or object");
    files.edit("33");
    published(3);
    require(x() == 33 && history.query().at("entries").size() == 1, "Repair failed or erased diagnostic history");

    files.edit("380");
    until(builds, pump, [&] { return status.staged; }, "No staged candidate");
    files.edit("40");
    pump();
    require(status.published == 3 && status.discarded == 1 && x() == 33, "Stale output published");
    until(builds, pump, [&] { return status.compiling; }, "No pending compilation");
    const auto started = status.builds;
    access.playing = true;
    pump();
    files.edit("41");
    pumpFor(pump);
    access = {false, true, false};
    files.edit("42");
    pumpFor(pump);
    access = {false, false, true};
    files.edit("43");
    pumpFor(pump);
    builds.setEnabled(false);
    access = {};
    files.edit("44");
    pumpFor(pump);
    require(status.paused && !status.enabled && status.builds == started && x() == 33 &&
            status.published == 3, "Read-only or disabled host wrote a candidate");
    builds.setEnabled(true);
    published(4);
    require(status.discarded == 2 && status.builds == started + 1 && x() == 44, "Resume did not coalesce saves");

    const auto beforeSchemaError = read(files.assembly);
    write(files.root / "assets/more/New.cs", "using Azure.Engine;\npublic sealed class New : ScriptBehaviour {}\n");
    until(builds, pump, [&] { return status.rejected == 2; }, "Unqualified type was accepted");
    require(builds.problems().front().code == "AZCS004" && builds.problems().front().line == 2 &&
            !fs::exists(files.root / "assets/more/New.azscript") && read(files.assembly) == beforeSchemaError,
            "Invalid .azscript schema reached disk");
    write(files.root / "assets/more/New.cs",
          "using Azure.Engine;\nnamespace ProjectScripts;\npublic sealed class New : ScriptBehaviour {}\n");
    published(5);
    require(status.newManifests == 1 && status.sources == 3 && status.behaviours == 2 &&
            status.parsed == 1 && fs::is_regular_file(files.root / "assets/more/New.azscript"),
            "New source did not receive one new manifest");
    const auto timestamp = fs::last_write_time(files.source);
    files.edit("55");
    fs::last_write_time(files.source, timestamp);
    published(6);
    require(x() == 55 && status.parsed == 1, "Content rescan missed a same-size same-timestamp edit");
    const auto conflict = files.root / "assets/Manual.azscript";
    const auto prior = read(files.assembly);
    write(conflict, R"({"schemaVersion":1,"type":"Manual.Existing","assembly":"assets:/compiled/ProjectScripts.dll"})");
    const auto manual = read(conflict);
    write(files.root / "assets/Manual.cs",
          "using Azure.Engine;\nnamespace ProjectScripts;\npublic sealed class Manual : ScriptBehaviour {}\n");
    until(builds, pump, [&] { return status.rejected == 3; }, "Existing manifest was overwritten");
    require(builds.problems().front().code == "AZCS003" && read(conflict) == manual &&
            read(files.assembly) == prior && x() == 55, "Publication conflict damaged live outputs");
    fs::remove(files.root / "assets/Manual.cs");
    files.edit("66");
    published(7);
    require(x() == 66 && scripts.errors().empty(), "Final runtime repair failed");
    const auto current = read(files.assembly);
    const auto invalidAsset = files.root / "assets/Unrelated.azscript";
    write(invalidAsset, R"({"schemaVersion":0,"type":"invalid"})");
    write(files.root / "assets/Additional.cs",
          "using Azure.Engine;\nnamespace ProjectScripts;\npublic sealed class Additional : ScriptBehaviour {}\n");
    until(builds, pump, [&] { return status.rejected == 4; }, "Missing index rejection");
    require(builds.problems().front().code == "AZCS003" && status.published == 7 && callbacks == 7 &&
            !fs::exists(files.root / "assets/Additional.azscript") && read(files.assembly) == current && x() == 66,
            "Rejected asset index replaced the working assembly or published a new manifest");
    fs::remove(invalidAsset);
    files.edit("77");
    published(8);
    require(x() == 77 && fs::is_regular_file(files.root / "assets/Additional.azscript"),
            "Index recovery did not activate the new script");
    const Json result{{"firstMs", first}, {"editMs", second}, {"builds", status.builds},
        {"published", status.published}, {"rejected", status.rejected}, {"discarded", status.discarded},
        {"reentries", status.reentries}, {"error", issue.at("code")}, {"line", issue.at("line")},
        {"sequence", {13, 23, 23, 33, 44, 55, 66, 77}}};
    files.edit("99");
    until(builds, pump, [&] { return status.compiling; }, "Closing during compile was not exercised");
    scripts.shutdown();
    scripts.shutdown();
    require(scripts.activeCount() == 0 && scripts.autoBuild() == nullptr, "Coordinator survived shutdown");
    const auto engine = files.root / "assets/engine";
    ManagedModule probe("coreclr", engine / "Azure.Engine.dll", engine / "Azure.Engine.runtimeconfig.json");
    ScriptHostSession session(std::make_shared<ScriptBindingHost>(runtime, game));
    const auto released = probe.call(session.api(), {{"operation", "diagnostics"}});
    require(released.at("liveContexts") == 0 && released.at("sessions") == 0 && released.at("objects") == 0,
            "Collectible script resources leaked");
    ManagedModule compiler("coreclr", files.options.compiler, engine / "Azure.Engine.runtimeconfig.json",
                           ManagedModule::EntryPoint::DevelopmentCompiler);
    const auto sessions = compiler.call({}, {{"operation", "diagnostics"}}).at("sessions");
    require(sessions == 0, "Roslyn retained a closed session");
    std::cout << result.dump() << '\n' << released.dump() << " compilerSessions=" << sessions << '\n';
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
