#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <nlohmann/json.hpp>

#include "SceneDocument.hpp"
namespace azurerender {
class AssetDatabase;
class Project final {
   public:
    static constexpr unsigned kSchemaVersion = 1;
    std::filesystem::path file;
    std::string id, name, startupScene;
    bool materialStencil = false;
    nlohmann::json runtimeConfiguration = nullptr;
    nlohmann::json scriptingConfiguration = {{"schemaVersion",1},{"backend","lua"}};
    std::map<std::string, std::filesystem::path> mounts;
    static nlohmann::json emptyRuntimeConfiguration();
    static void create(const std::filesystem::path& directory, const std::string& name);
    // Templates contain a project.azureproject document and an assets directory.
    static void createFromTemplate(const std::filesystem::path& directory, const std::string& name,
                                   const std::filesystem::path& templateRoot);
    static Project load(const std::filesystem::path& file);
    [[nodiscard]] SceneDocument loadStartupScene() const;
    [[nodiscard]] SceneDocument loadScene(const std::filesystem::path& sceneFile) const;
    [[nodiscard]] SceneDocument loadScene(const std::filesystem::path& sceneFile,
        const AssetDatabase& assets) const;
    [[nodiscard]] std::filesystem::path resolve(const std::string& virtualPath) const;
};
}  // namespace azurerender
