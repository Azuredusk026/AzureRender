#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

#include "runtime/Project.hpp"
#include "resources/ResourceLocator.hpp"
using azurerender::Project;
void require(bool value) {
    if (!value) throw std::runtime_error("Project assertion failed");
}
template <class F>
void rejects(F f) {
    bool caught = false;
    try {
        f();
    } catch (const std::exception&) {
        caught = true;
    }
    require(caught);
}
int main() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("azure-project-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        Project::create(root, "Test Project");
        auto project = Project::load(root / "project.azureproject");
        require(project.loadStartupScene().renderSettings.sceneType ==
                azurerender::SceneType::Sample);
        require(project.loadStartupScene().resources.size() == 1);
        require(project.name == "Test Project");
        const auto neutral = nlohmann::json{
            {"schemaVersion", 1}, {"input", nlohmann::json::object()}, {"systems", nlohmann::json::array()}};
        require(project.runtimeConfiguration == neutral);
        const auto duplicate = root.parent_path() / (root.filename().string() + "-from-scene");
        std::filesystem::create_directories(duplicate);
        const auto metadata = "assets/startup.azscene.azmeta";
        const nlohmann::json importSettings = {
            {"schemaVersion", 1}, {"id", "416df5c1-10a9-4567-8bc7-b479da04c126"},
            {"settings", {{"quality", "preview"}}}, {"dependencies", nlohmann::json::array()}};
        std::ofstream(root / metadata) << importSettings;
        std::filesystem::create_directories(root / "assets/.azure");
        std::ofstream(root / "assets/.azure/cache") << "private cache";
        std::ofstream(root / "assets/save.tmp") << "pending";
        Project::createFromTemplate(duplicate, "Scene copy", root);
        const auto sceneCopy = Project::load(duplicate / "project.azureproject");
        require(sceneCopy.name == "Scene copy" && sceneCopy.id != project.id);
        require(sceneCopy.runtimeConfiguration == neutral && sceneCopy.startupScene == project.startupScene);
        require(sceneCopy.loadStartupScene().resources.size() == 1);
        require(nlohmann::json::parse(std::ifstream(duplicate / metadata)) == importSettings);
        require(!std::filesystem::exists(duplicate / "assets/.azure"));
        require(!std::filesystem::exists(duplicate / "assets/save.tmp"));
        rejects([&] { Project::createFromTemplate(root / "assets/child", "Recursive copy", root); });
        require(!std::filesystem::exists(root / "assets/child"));
        const auto invalid = duplicate.parent_path() / (duplicate.filename().string() + "-invalid");
        const auto descriptor = nlohmann::json::parse(std::ifstream(sceneCopy.file));
        auto incompatible = descriptor;
        incompatible["engine"]["projectApiVersion"] = 2;
        std::ofstream(sceneCopy.file) << incompatible;
        std::filesystem::create_directory(invalid);
        rejects([&] { Project::createFromTemplate(invalid, "Future version", duplicate); });
        require(std::filesystem::is_empty(invalid));
        std::filesystem::remove(invalid);
        std::ofstream(sceneCopy.file) << descriptor;
        std::filesystem::remove(duplicate / "assets/startup.azscene");
        rejects([&] { Project::createFromTemplate(invalid, "Broken scene", duplicate); });
        require(!std::filesystem::exists(invalid));
        std::filesystem::remove_all(duplicate);
        require(!project.id.empty());
        require(project.resolve("assets:/startup.azscene") ==
                std::filesystem::weakly_canonical(root / "assets/startup.azscene"));
        rejects([&] { (void)project.resolve("assets:/../escape"); });
        rejects([&] { (void)project.resolve("assets:/C:/escape"); });
        rejects([&] { (void)project.resolve("unknown:/file"); });
        rejects([&] { Project::create(root, "overwrite"); });
        const auto moved = root.string() + "-moved";
        std::filesystem::rename(root, moved);
        project = Project::load(std::filesystem::path(moved) / "project.azureproject");
        require(project.resolve(project.startupScene) ==
                std::filesystem::weakly_canonical(std::filesystem::path(moved) /
                                                  "assets/startup.azscene"));
        auto edit = [&](const std::string& text) { std::ofstream(project.file) << text; };
        edit(R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":"assets","localPath":".azure/local/assets"}],"startupScene":"assets:/startup.azscene"})");
        const auto local = project.file.parent_path() / ".azure/local/assets";
        require(Project::load(project.file).resolve(project.startupScene) == project.resolve(project.startupScene));
        std::filesystem::create_directories(local.parent_path());
        std::ofstream(local) << "not a directory";
        rejects([&] { Project::load(project.file); });
        std::filesystem::remove(local);
        std::filesystem::create_directory(local);
        rejects([&] { Project::load(project.file); });
        rejects([&] { Project::createFromTemplate(duplicate, "Incomplete local", project.file.parent_path()); });
        require(!std::filesystem::exists(duplicate));
        std::filesystem::copy_file(project.resolve(project.startupScene), local / "startup.azscene");
        require(Project::load(project.file).resolve(project.startupScene) == local / "startup.azscene");
        std::ofstream(local / "local-only.txt") << "local";
        Project::createFromTemplate(duplicate, "Local template", project.file.parent_path());
        const auto snapshot = Project::load(duplicate / "project.azureproject");
        require(snapshot.name == "Local template" && snapshot.loadStartupScene().resources.size() == 1);
        require(std::filesystem::is_regular_file(snapshot.resolve("assets:/local-only.txt")));
        require(!std::filesystem::exists(duplicate / metadata));
        require(!nlohmann::json::parse(std::ifstream(snapshot.file)).at("mounts").at(0).contains("localPath"));
        std::filesystem::remove_all(duplicate);
        // A required import must not be silently replaced by the sibling test resources.
        edit(R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":".azure/local/assets"}],"startupScene":"assets:/startup.azscene"})");
        Project::createFromTemplate(duplicate, "Required import", project.file.parent_path());
        const auto imported = Project::load(duplicate / "project.azureproject");
        require(std::filesystem::is_regular_file(imported.resolve("assets:/local-only.txt")));
        require(imported.resolve("assets:/startup.azscene") ==
                std::filesystem::weakly_canonical(duplicate / "assets/startup.azscene"));
        std::filesystem::remove_all(duplicate);
        edit(R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":".azure/unavailable/assets"}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        rejects([&] { Project::createFromTemplate(duplicate, "Missing import", project.file.parent_path()); });
        require(!std::filesystem::exists(duplicate));
        edit(R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":"assets","localPath":"../outside"}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        edit(R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":"assets","localPath":""}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        edit(R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":"assets","localPath":7}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        edit(R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":"assets"}],"startupScene":"assets:/startup.azscene","scripting":{"schemaVersion":99,"backend":"lua"}})");
        rejects([&] { Project::load(project.file); });
        edit(R"({"schemaVersion":1,"id":"x","name":"x","engine":{"id":"AzureRender","projectApiVersion":99},"mounts":[{"name":"assets","path":"assets"}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        edit(R"({"schemaVersion":99})");
        rejects([&] { Project::load(project.file); });
        edit(
            R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":"assets"},{"name":"assets","path":"assets"}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        edit(
            R"({"schemaVersion":1,"id":"x","name":"x","mounts":[{"name":"assets","path":"../outside"}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        edit(R"({"schemaVersion":4294967297,"id":"x","name":"x","mounts":[{"name":"assets","path":"assets"}],"startupScene":"assets:/startup.azscene"})");
        rejects([&] { Project::load(project.file); });
        edit("broken json");
        rejects([&] { Project::load(project.file); });
        std::filesystem::remove_all(moved);
        const auto gameRoot=root.string()+"-game";
        const auto source = azurerender::ResourceLocator().publicAsset("gameplay");
        Project::createFromTemplate(gameRoot, "Game Template", source);
        auto game = Project::load(std::filesystem::path(gameRoot)/"project.azureproject");
        require(game.startupScene=="assets:/courtyard.azurelevel" && game.name=="Game Template" && game.id!=project.id);
        require(game.loadStartupScene().nodes.size()==3 && std::filesystem::is_regular_file(game.resolve("assets:/hud.rml")));
        rejects([&] { Project::createFromTemplate(gameRoot, "Overwrite", source); });
        std::filesystem::remove_all(gameRoot);
        std::cout << "Project contracts passed\n";
    } catch (const std::exception& error) {
        std::filesystem::remove_all(root);
        std::cerr << error.what() << "\n";
        return 1;
    }
}
