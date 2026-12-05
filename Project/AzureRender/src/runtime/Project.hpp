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
    static void create(const std::filesystem::path& directory, const std::string& name);
    static void createGame(const std::filesystem::path& directory, const std::string& name);
    static Project load(const std::filesystem::path& file);
    [[nodiscard]] SceneDocument loadStartupScene() const;
    [[nodiscard]] SceneDocument loadScene(const std::filesystem::path& sceneFile) const;
    [[nodiscard]] SceneDocument loadScene(const std::filesystem::path& sceneFile,
        const AssetDatabase& assets) const;
    [[nodiscard]] std::filesystem::path resolve(const std::string& virtualPath) const;
};
}  // namespace azurerender
