#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <set>
#include <stdexcept>

#include "app/AzureRenderApp.hpp"
#include "app/CommandLine.hpp"
#include "platform/GlfwFrontend.hpp"
#include "platform/HeadlessFrontend.hpp"
#include "platform/NativeArguments.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "resources/ResourceLocator.hpp"
#include "render/EnvironmentAsset.hpp"
#include "runtime/Project.hpp"
#include "runtime/ProjectSaveStore.hpp"
#include "runtime/StudioLightLibrary.hpp"
#include "runtime/ProjectRenderEnvironment.hpp"
#include "runtime/ProjectReferenceViews.hpp"
#include "runtime/AssetDatabase.hpp"
#include "runtime/Level.hpp"
#include "assets/AssetDecodeBatch.hpp"
#include "assets/GltfLoader.hpp"
#include "assets/GltfSceneImageCache.hpp"
#include "runtime/SceneDocument.hpp"
#include "app/ProjectRuntimeAssembly.hpp"
#include "AzureRuntimeCatalog.hpp"
#include "runtime/GameRuntime.hpp"
int main(int argc, char** argv) {
    try {
        azurerender::application::installRuntimePlugins(azurerender::application::systemCatalog());
        const auto native=azurerender::nativeArguments(argc,argv);
        argc=static_cast<int>(native.size());
        std::string projectPath, createPath;
        bool check = false, gameTemplate = false;
        std::vector<std::string> args;
        std::string runtimeReport, saveRoot;
        for (int i = 1; i < argc; ++i) {
            std::string arg = native[i];
            if (arg == "--project" || arg == "--create-project" || arg == "--create-game") {
                if (arg == "--create-game") gameTemplate = true;
                if (++i == argc) throw std::runtime_error("Missing value for " + arg);
                auto& path = arg == "--project" ? projectPath : createPath;
                if (!path.empty()) throw std::runtime_error("Duplicate option: " + arg);
                path = native[i];
            } else if (arg == "--runtime-report") {
                if (++i >= argc || !runtimeReport.empty()) throw std::runtime_error("Expected one runtime report path");
                runtimeReport = native[i];
            } else if (arg == "--save-root") {
                if (++i >= argc || !saveRoot.empty() || native[i].empty())
                    throw std::runtime_error("Expected one project save directory");
                saveRoot = native[i];
            } else if (arg == "--check-project") {
                check = true;
            } else
                args.push_back(arg);
        }
        if (!createPath.empty()) {
            if (!projectPath.empty() || check || !args.empty() || !runtimeReport.empty() || !saveRoot.empty())
                throw std::runtime_error("--create-project is a standalone command");
            const auto directory = std::filesystem::u8path(createPath);
            const auto name = directory.filename().u8string();
            if (gameTemplate) azurerender::application::createGameProject(directory, name);
            else azurerender::Project::create(directory, name);
            std::cout << "Project created: " << createPath << '\n';
            return EXIT_SUCCESS;
        }
        AzureRenderOptions initial;
        if (!saveRoot.empty() && projectPath.empty()) throw std::runtime_error("--save-root requires --project");
        initial.projectFile = projectPath;
        initial.runtimeReportPath = runtimeReport;
        if (!projectPath.empty()) {
            std::filesystem::path environment;
            initial.projectStartup = std::make_shared<const azurerender::ProjectStartup>(
                azurerender::loadProjectWithRenderEnvironment(std::filesystem::u8path(projectPath), environment));
            initial.environmentPath = environment.u8string();
            // A mounted project environment feeds the global panorama sampler.
            // Local probe cubemaps are valid assets but cannot occupy this slot.
            if (check && !environment.empty()) {
                static_cast<void>(azurerender::loadEnvironmentImage(
                    {initial.environmentPath, azurerender::EnvironmentProjection::Equirectangular}));
            }
            const auto& project = initial.projectStartup->project();
            if (!saveRoot.empty() && !check)
                initial.playerPreferences = std::make_shared<const azurerender::ProjectSaveStore>(
                    std::filesystem::u8path(saveRoot), project.id);
            const auto& scene = initial.projectStartup->level().scene;
            initial.renderSettings = scene.renderSettings;
            initial.sceneDocument = scene;
            if (!initial.sceneDocument->resources.empty())
                initial.assetPath = initial.sceneDocument->resources.front().path.u8string();
            std::cout << "Project loaded: " << project.name << " (" << project.id << ")\n";
        }
        auto cli = azurerender::parseCommandLine(args, std::move(initial));
        if (!cli.editorScenePath.empty() || cli.options.editorMode || !cli.createScenePath.empty())
            throw std::runtime_error(
                "Player accepts runtime scene options; editor commands belong to AzureRender");
        if (cli.showHelp) {
            std::cout << "AzurePlayer --project <project.azureproject> [runtime "
                         "options]\nAzurePlayer --create-project <empty-directory>\nAzurePlayer --create-game <empty-directory>\nAzurePlayer "
                         "--project <file> --check-project\n"
                      << "P: pause/resume runtime, O: advance one paused frame\n"
                      << "--runtime-report <file>: write final World snapshot\n"
                      << "--save-root <directory>: store project saves under an explicit profile root\n";
            std::istringstream help(azurerender::commandLineHelp());
            for (std::string line; std::getline(help, line);)
                if (line.find("--editor") == std::string::npos &&
                    line.find("--create-scene") == std::string::npos)
                    std::cout << line << '\n';
            return EXIT_SUCCESS;
        }
        if (cli.showVersion) {
            std::cout << "AzurePlayer " AZURERENDER_VERSION "\n";
            return EXIT_SUCCESS;
        }
        if (check) {
            if (projectPath.empty()) throw std::runtime_error("--check-project requires --project");
            const auto& startup=*cli.options.projectStartup;
            const auto& project=startup.project();
            auto referenceViews=azurerender::loadProjectReferenceViews(project);
            auto assets=startup.assets();
            // Startup already parsed and validated the animated meshes. Check
            // every other model once, including assets outside the active level.
            const auto& prepared = startup.level().preparedMeshes;
            std::vector<std::filesystem::path> models;
            std::set<std::string> checkedWorlds;
            const auto checkWorld = [&checkedWorlds](const azurerender::WorldEnvironment& world) {
                if (!world.selected() || !checkedWorlds.insert(world.studioLight).second) return;
                const auto& light = azurerender::StudioLightLibrary::installed().require(world.studioLight);
                const auto image = azurerender::loadEnvironmentImage(
                    {light.radiance->path, azurerender::EnvironmentProjection::Equirectangular});
                if (image.width != light.width || image.height * 2 != light.width)
                    throw std::runtime_error("Wrong studio light dimensions: " + light.id);
                std::cout << "Studio light: " << light.id << " " << image.width << "x" << image.height << '\n';
            };
            checkWorld(startup.level().scene.renderSettings.sky.world);
            for (const auto& item : assets.records()) {
                const auto& path = item.second.path;
                if (path.extension() == ".gltf" || path.extension() == ".glb") {
                    if (!prepared.count(path.lexically_normal().generic_u8string())) models.push_back(path);
                } else if (path.extension() == ".azurelevel") {
                    try {
                        checkWorld(azurerender::Level::load(path, assets).scene.renderSettings.sky.world);
                    } catch (const std::exception& error) {
                        throw std::runtime_error("Project asset '" + path.u8string() + "': " + error.what());
                    }
                }
            }
            // Scenario variants often share atlases. Cache only decoded pixels.
            const auto budget = azurerender::GltfSceneImageCache::budget(std::getenv("AZURERENDER_SCENE_IMAGE_CACHE_MIB"));
            azurerender::GltfSceneImageCache images(budget);
            const auto workers = azurerender::detail::useDecodeWindow() ? azurerender::detail::decodeConcurrency(4) : 1;
            azurerender::detail::decodeAssetBatch(models.size(), workers, [&](std::size_t index) {
                const auto& path = models[index];
                try {
                    bool selfContained = false;
                    static_cast<void>(azurerender::loadSceneGltfAsset(path.u8string(), selfContained,
                                                                     budget ? &images : nullptr));
                } catch (const std::exception& error) {
                    throw std::runtime_error("Project asset '" + path.u8string() + "': " + error.what());
                }
            });
            std::cout << "Project models: " << prepared.size() << " prepared, " << models.size() << " checked\n";
            azurerender::RuntimeLifecycle runtime;runtime.loadScene(startup.level().scene);runtime.start();
            auto game = azurerender::application::createGame(runtime, project);
            game->setReferenceViews(std::move(referenceViews.views));
            auto scripts = azurerender::application::scripts(project, runtime, *game, assets);
            scripts->shutdown();
            if (budget) std::cout << "Project decode cache hits: " << images.statistics().hits << '\n';
            std::cout << "Project validation passed\n";
            return EXIT_SUCCESS;
        }
        if (cli.checkResources) {
            const azurerender::ResourceLocator locator(std::filesystem::u8path(cli.options.resourceRoot));
            std::cout << locator.shaderDirectory() << '\n'
                      << locator.publicAsset("test_model.gltf") << '\n';
            return EXIT_SUCCESS;
        }
        if (!cli.scenePath.empty()) {
            auto scene = azurerender::SceneDocument::load(std::filesystem::u8path(cli.scenePath));
            auto sceneOptions = cli.options;
            sceneOptions.renderSettings = scene.renderSettings;
            cli = azurerender::parseCommandLine(args, std::move(sceneOptions));
            if (!scene.resources.empty())
                cli.options.assetPath = scene.resources.front().path.u8string();
            cli.options.sceneDocument = std::move(scene);
        }
        if (projectPath.empty() && cli.scenePath.empty())
            throw std::runtime_error("Player requires --project or --scene");
        azurerender::RuntimeDiagnostics::instance().configure("captures/azureplayer.log.jsonl");
        AzureRenderApp app(cli.options.headless ? azurerender::makeHeadlessHostFrontend
                                                 : azurerender::makeGlfwHostFrontend);
        app.run(cli.options, std::filesystem::u8path(saveRoot));
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "AzurePlayer: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
