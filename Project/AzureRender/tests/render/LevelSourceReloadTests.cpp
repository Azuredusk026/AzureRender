#include "ReloadFixture.hpp"
#include "render/RenderViewContext.hpp"
#include "render/reload/SceneProgramSettings.hpp"
#include "resources/ResourceLocator.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/MaterialDocument.hpp"

using namespace reload_test;
int main(int argc, char** argv) try {
    require(argc == 2, "Expected build catalog");
    Workspace files(argv[1], {"background.frag.spv"});
    files.options.outputs = {"background.frag.spv"};
    const auto root = files.root / "game";
    Project::create(root, "Level source reload");
    auto project = Project::load(root / "project.azureproject");
    const auto material = root / "assets/surface.azurematerial";
    auto surface = MaterialData::defaults("azure.pbr");
    save(material, surface.encode().dump());
    const auto model = root / "assets/cube.gltf";
    fs::copy_file(ResourceLocator().publicAsset("scene_inspector/assets/cube.gltf"), model);
    AssetDatabase database(project);
    database.refresh();
    const auto slot = inspectMaterialSlots(model).at(0);
    const auto uuid = database.idForPath("assets:/surface.azurematerial");
    auto document = Json::parse(R"({"schemaVersion":1,"id":"source","sceneType":"character",
        "resources":[{"id":"cube","asset":"assets:/cube.gltf"}],"prefabs":[],
        "nodes":[{"id":"node","resourceId":"cube","components":{}}]})");
    document["nodes"][0]["materialSlots"][slot] = uuid;
    save(root / "assets/test.azurelevel", document.dump());
    project.startupScene = "assets:/test.azurelevel";
    fs::path generation;
    {
        RuntimeLifecycle runtime;
        runtime.start();
        LevelSession session(project, runtime);
        session.setAutomaticRefresh(false);
        session.setRenderReload(files.options);
        const auto entity = [&] { return runtime.world().handle(runtime.entity("node")).generation; };
        const auto identity = entity();
        const auto source = files.sources / "background.frag";
        const auto original = read(source);
        const auto initial = session.current().resourceKey;
        const auto owner = std::this_thread::get_id();
        int uploads = 0, commits = 0;
        bool fail = false;
        session.setPreloadHandler([&](const Level& level) {
            require(RenderViewContext{}.backgroundPipelinePreparation, "Live candidate must prepare in background");
            require(std::this_thread::get_id() == owner && level.resourceKey != session.current().resourceKey,
                    "Upload modified the live resources");
            const auto* programs = SceneProgramSettings::get(&level.scene.renderSettings);
            require(programs && programs->lease, "Missing program generation");
            require(fs::file_size(fs::u8path(programs->directory) / "background.frag.spv") > 20, "Missing shader");
            return ++uploads % 3 == 0;
        });
        session.setPrepareHandler([&](const Level& level) {
            require(std::this_thread::get_id() == owner && uploads % 3 == 0, "Early host publication");
            if (fail) throw std::runtime_error("Host rejected revision");
            generation = fs::u8path(SceneProgramSettings::get(&level.scene.renderSettings)->directory);
            ++commits;
        });
        int events = 0;
        const auto until = [&](auto predicate) {
            const auto deadline = std::chrono::steady_clock::now() + 12s;
            for (;;) {
                if (session.poll()) ++events;
                require(!RenderViewContext{}.backgroundPipelinePreparation, "Background policy escaped a live upload");
                require(session.lastError().empty(), session.lastError());
                const auto* service = session.renderReload();
                require(service != nullptr, "No source service");
                if (predicate(service->status())) return;
                require(std::chrono::steady_clock::now() < deadline, service->diagnostics().query().dump());
                std::this_thread::sleep_for(2ms);
            }
        };
        until([](const auto& s) { return s.ready; });
        save(source, original + "\n// revision 1\n");
        until([](const auto& s) { return s.generation == 1; });
        require(events == 1 && commits == 1 && uploads == 3 && session.current().resourceKey != initial &&
                entity() == identity && fs::is_directory(generation), "Level reload lost entity state or lease");
        const auto firstKey = session.current().resourceKey;
        fail = true;
        save(source, original + "\n// revision 2\n");
        until([](const auto& s) { return s.failures == 1; });
        require(session.current().resourceKey == firstKey && fs::is_directory(generation) &&
                session.revision() == 2 && events == 1 && commits == 1, "Rejected revision became visible");
        fail = false;
        save(source, original);
        until([](const auto& s) { return s.generation == 2; });
        require(events == 2 && commits == 2 && uploads == 9 && session.revision() == 3 && entity() == identity &&
                session.renderReload()->diagnostics().query()["entries"].empty(), "Recovery failed");
        const auto before = session.current().resourceKey;
        save(material, "{\n    bad\n}");
        until([](const auto& s) { return s.failures == 2; });
        require(session.current().resourceKey == before && events == 2, "Invalid material reached host");
        surface.parameters["baseColor"] = {0.1, 0.2, 0.5, 1.0};
        save(material, surface.encode().dump());
        until([](const auto& s) { return s.generation == 3; });
        const auto& binding = session.current().scene.nodes.at(0).resolvedMaterials.at(slot);
        require(events == 3 && commits == 3 && uploads == 12 && binding.snapshot &&
                binding.snapshot->parameters == surface.parameters && session.renderReload()->status().compilations == 3 &&
                session.renderReload()->diagnostics().query()["entries"].empty(), "Material snapshot mismatch");
        std::cout << "published=" << events << " uploads=" << uploads << " rejected=2 shaderEntityPreserved=1\n";
        session.setRenderReload({});
        require(!session.renderReload() && fs::is_directory(generation), "Current level lost its lease");
    }
    require(!fs::exists(generation), "Leaked program directory");
    files.checkRetirement();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
