#include "Project.hpp"
#include "runtime/ProjectRenderEnvironment.hpp"
#include "MaterialDocument.hpp"
#include "runtime/Level.hpp"
#include "runtime/ColorGradingLutBinding.hpp"
#include "runtime/SkyMaterialBinding.hpp"

#include <algorithm>
#include <optional>
#include <fstream>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <random>
#include <sstream>
#include <stdexcept>

#include "SceneDocument.hpp"
#include "resources/ResourceLocator.hpp"
namespace azurerender {
namespace {
std::filesystem::path inside(const std::filesystem::path& root, const std::filesystem::path& path) {
    if (path.empty() || path.is_absolute() || path.has_root_name())
        throw std::runtime_error("Project path must be relative: " + path.u8string());
    const auto base = std::filesystem::weakly_canonical(root);
    const auto result = std::filesystem::weakly_canonical(base / path);
    const auto relative = result.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("Project path escapes mount: " + path.u8string());
    return result;
}
bool mountName(const std::string& name) {
    if (name.empty() || name == "engine") return false;
    for (const unsigned char c : name)
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_') return false;
    return true;
}
std::string uuid() {
    std::random_device random;
    unsigned char bytes[16];
    for (auto& byte : bytes) byte = static_cast<unsigned char>(random());
    bytes[6] = static_cast<unsigned char>((bytes[6] & 15) | 64);
    bytes[8] = static_cast<unsigned char>((bytes[8] & 63) | 128);
    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out << '-';
        out << std::setw(2) << static_cast<unsigned>(bytes[i]);
    }
    return out.str();
}

namespace fs = std::filesystem;
using Json = nlohmann::json;

fs::path mountDirectory(const fs::path& directory, const Json& entry) {
    auto root = inside(directory, entry.at("path").get<std::string>());
    // Keep the scene, animation graph and rig together as one content tree.
    if (const auto local = entry.find("localPath"); local != entry.end()) {
        const auto candidate = inside(directory, local->get<std::string>());
        if (fs::exists(candidate)) root = candidate;
    }
    if (!fs::is_directory(root))
        throw std::runtime_error("Mount directory missing: " + root.u8string());
    return root;
}

Json readProjectDocument(const fs::path& file) {
    std::ifstream input(file);
    if (!input) throw std::runtime_error("Cannot open project: " + file.u8string());
    auto document = Json::parse(input);
    const auto& version = document.at("schemaVersion");
    if (!version.is_number_integer() || version != Project::kSchemaVersion)
        throw std::runtime_error("Unsupported project schemaVersion");
    if (const auto engine = document.find("engine"); engine != document.end()) {
        if (!engine->is_object() || engine->value("id", std::string{}) != "AzureRender" ||
            !engine->contains("projectApiVersion") || !engine->at("projectApiVersion").is_number_integer() ||
            engine->at("projectApiVersion") != 1)
            throw std::runtime_error("Incompatible engine project API; this engine supports version 1");
    }
    return document;
}

template<class Prepare>
void createProject(const fs::path& directory, const std::string& name, Prepare prepare) {
    if (directory.empty() || name.empty())
        throw std::invalid_argument("Project directory and name must be nonempty");
    auto target = fs::absolute(directory).lexically_normal();
    if (!target.has_filename()) target = target.parent_path();
    const bool existing = fs::exists(target);
    if (existing && (fs::is_symlink(target) || !fs::is_directory(target) || !fs::is_empty(target)))
        throw std::runtime_error("Project directory must be empty: " + target.u8string());

    const auto candidate = target.parent_path() / (".azure-template-" + uuid());
    if (!fs::create_directories(candidate)) throw std::runtime_error("Cannot reserve project staging directory");
    try {
        fs::create_directory(candidate / "assets");
        auto document = prepare(candidate / "assets");
        document["id"] = uuid();
        document["name"] = name;
        document["engine"] = {{"id", "AzureRender"}, {"projectApiVersion", 1}, {"createdWith", AZURERENDER_VERSION}};
        const auto file = candidate / "project.azureproject";
        {
            std::ofstream output(file);
            output << document.dump(2) << '\n';
            output.close();
            if (!output) throw std::runtime_error("Cannot write project: " + directory.u8string());
        }
        static_cast<void>(Project::load(file).loadStartupScene());
        fs::remove_all(candidate / ".azure");
        if (existing) fs::remove(target); // Only an empty directory can be removed.
        fs::rename(candidate, target);
    } catch (...) {
        std::error_code ignored;
        fs::remove_all(candidate, ignored);
        if (existing) fs::create_directory(target, ignored);
        throw;
    }
}

} // namespace

nlohmann::json Project::emptyRuntimeConfiguration() {
    return {{"schemaVersion", 1}, {"input", Json::object()}, {"systems", Json::array()}};
}

void Project::create(const std::filesystem::path& directory, const std::string& name) {
    createProject(directory, name, [](const fs::path& assets) {
        auto scene = SceneDocument::fromAsset("engine:/assets_public/test_model.gltf");
        scene.sceneId = "startup";
        scene.renderSettings.sceneType = SceneType::Sample;
        scene.save(assets / "startup.azscene");
        return Json{
            {"schemaVersion", kSchemaVersion},
            {"runtime", emptyRuntimeConfiguration()},
            {"mounts", Json::array({{{"name", "assets"}, {"path", "assets"}}})},
            {"startupScene", "assets:/startup.azscene"},
        };
    });
}

void Project::createFromTemplate(const std::filesystem::path& directory, const std::string& name,
                                 const std::filesystem::path& templateRoot) {
    const auto source = fs::canonical(templateRoot);
    // Compare existing directories by identity, including case aliases on Windows.
    auto parent = fs::weakly_canonical(fs::absolute(directory));
    while (parent != parent.root_path()) {
        if (fs::exists(parent) && fs::equivalent(parent, source))
            throw std::invalid_argument("Project destination must be outside its template");
        parent = parent.parent_path();
    }
    createProject(directory, name, [&](const fs::path& assets) {
        auto document = readProjectDocument(inside(source, "project.azureproject"));
        auto content = inside(source, "assets");
        for (auto& mount : document.at("mounts")) {
            if (mount.at("name") != "assets") continue;
            content = mountDirectory(source, mount);
            if (fs::equivalent(source, content))
                throw std::runtime_error("Template assets must be a subdirectory");
            // The new project owns this snapshot even if the template is moved.
            mount["path"] = "assets";
            mount.erase("localPath");
        }
        for (auto it = fs::recursive_directory_iterator(content); it != fs::recursive_directory_iterator(); ++it) {
            const auto& path = it->path();
            if (path.filename() == ".azure") {
                it.disable_recursion_pending();
                continue;
            }
            if (it->is_symlink()) throw std::runtime_error("Template assets must be local files");
            if (!it->is_regular_file() || path.extension() == ".tmp") continue;
            const auto output = assets / path.lexically_relative(content);
            fs::create_directories(output.parent_path());
            fs::copy_file(path, output);
        }
        return document;
    });
}

namespace {
std::filesystem::path resolveProjectRenderEnvironment(const Project& project, const nlohmann::json& document) {
    const auto binding = document.find("renderEnvironment");
    if (binding == document.end()) return {};
    if (!binding->is_object() || binding->size() != 2 || !binding->contains("schemaVersion") ||
        !binding->at("schemaVersion").is_number_integer() || binding->at("schemaVersion") != 1 ||
        !binding->contains("asset") || !binding->at("asset").is_string())
        throw std::invalid_argument("renderEnvironment requires schemaVersion 1 and an asset reference");

    const auto reference = binding->at("asset").get<std::string>();
    const auto separator = reference.find(":/");
    if (separator == std::string::npos || !project.mounts.count(reference.substr(0, separator)))
        throw std::invalid_argument("renderEnvironment.asset requires a project mount: " + reference);
    try {
        const auto path = project.resolve(reference);
        if (!std::filesystem::is_regular_file(path))
            throw std::invalid_argument("Expected a regular environment image: " + reference);
        return path;
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string("renderEnvironment.asset: ") + error.what());
    }
}

Project loadProject(const std::filesystem::path& path, std::filesystem::path* environment) {
    try {
        const auto document = readProjectDocument(path);
        Project project;
        project.materialStencil = document.value("materialStencil", false);
        if(document.contains("scripting")) {
            project.scriptingConfiguration=document.at("scripting");
            const auto& configuration=project.scriptingConfiguration;
            if(!configuration.is_object() || !configuration.contains("schemaVersion")
                || !configuration.at("schemaVersion").is_number_integer() || configuration.at("schemaVersion")!=1
                || !configuration.contains("backend") || !configuration.at("backend").is_string()
                || configuration.at("backend").get<std::string>().empty())
                throw std::invalid_argument("Unsupported scripting configuration");
        }
        if(document.contains("runtime")) {
            project.runtimeConfiguration=document.at("runtime");
            if(!project.runtimeConfiguration.is_object()||!project.runtimeConfiguration.contains("schemaVersion")
                ||!project.runtimeConfiguration.at("schemaVersion").is_number_integer()||project.runtimeConfiguration.at("schemaVersion")!=1)
                throw std::invalid_argument("Unsupported runtime configuration");
        }
        project.file = std::filesystem::weakly_canonical(path);
        project.id = document.at("id").get<std::string>();
        project.name = document.at("name").get<std::string>();
        if (project.id.empty() || project.name.empty())
            throw std::runtime_error("Project id and name must be nonempty");
        const auto& mounts = document.at("mounts");
        if (!mounts.is_array() || mounts.empty())
            throw std::runtime_error("Project mounts must be a nonempty array");
        for (const auto& entry : mounts) {
            const auto name = entry.at("name").get<std::string>();
            if (!mountName(name))
                throw std::runtime_error("Invalid or reserved mount name: " + name);
            const auto root = mountDirectory(project.file.parent_path(), entry);
            if (!project.mounts.emplace(name, root).second)
                throw std::runtime_error("Duplicate project mount: " + name);
        }
        project.startupScene = document.at("startupScene").get<std::string>();
        if (!std::filesystem::is_regular_file(project.resolve(project.startupScene)))
            throw std::runtime_error("startupScene missing");
        auto resolvedEnvironment = resolveProjectRenderEnvironment(project, document);
        if (environment) *environment = std::move(resolvedEnvironment);
        return project;
    } catch (const std::exception& error) {
        throw std::runtime_error("Project '" + path.u8string() + "': " + error.what());
    }
}
}  // namespace

Project Project::load(const std::filesystem::path& path) {
    return loadProject(path, nullptr);
}

Project loadProjectWithRenderEnvironment(const std::filesystem::path& path,
                                        std::filesystem::path& environment) {
    return loadProject(path, &environment);
}
SceneDocument Project::loadStartupScene() const {
    return loadScene(resolve(startupScene));
}
namespace {
SceneDocument loadProjectScene(const Project& project, const std::filesystem::path& sceneFile,
    const AssetDatabase* prepared) {
    if (sceneFile.extension() == ".azurelevel") {
        if (prepared) return Level::load(sceneFile, *prepared).scene;
        AssetDatabase assets(project); assets.refresh();
        return Level::load(sceneFile, assets).scene;
    }
    auto scene = SceneDocument::load(sceneFile);
    for (auto& resource : scene.resources) {
        const auto path = resource.path.generic_u8string();
        if (path.find(":/") != std::string::npos)
            resource.path = project.resolve(path);
        else {
            if (resource.path.is_absolute())
                throw std::runtime_error(
                    "Project scene resource must use a virtual or relative path: " + path);
            resource.path = inside(
                project.file.parent_path(),
                (sceneFile.parent_path() / resource.path).lexically_relative(project.file.parent_path()));
        }
        if (!std::filesystem::is_regular_file(resource.path))
            throw std::runtime_error("Scene resource missing: " + resource.path.u8string());
    }
    if(scene.renderSettings.sky.material||!scene.viewFog.asset.empty()||!scene.renderSettings.grade.lut.asset.empty()||std::any_of(scene.nodes.begin(),scene.nodes.end(),[](const auto& node){return !node.materialSlots.empty();})){
        std::optional<AssetDatabase> owned;
        if (!prepared) { owned.emplace(project); owned->refresh(); prepared=&*owned; }
        const auto& assets=*prepared;
        resolveSceneMaterials(scene,assets);
        resolveSkyImages(scene.renderSettings.sky, assets);
        if(!scene.viewFog.asset.empty())scene.viewFog.asset=assets.resolveReference(scene.viewFog.asset).u8string();
        auto& lut=scene.renderSettings.grade.lut;
        if(!lut.asset.empty()){
            resolveColorGradingLutSettings(lut,&assets);
        }
    }
    return scene;
}
} // namespace
SceneDocument Project::loadScene(const std::filesystem::path& sceneFile) const {
    return loadProjectScene(*this, sceneFile, nullptr);
}
SceneDocument Project::loadScene(const std::filesystem::path& sceneFile, const AssetDatabase& assets) const {
    const auto& owner=assets.project();
    if (!assets.version() || owner.id!=id || owner.file!=file || owner.mounts!=mounts)
        throw std::invalid_argument("Scene resolver must be refreshed and belong to the same project and mounts");
    return loadProjectScene(*this, sceneFile, &assets);
}
std::filesystem::path Project::resolve(const std::string& virtualPath) const {
    const auto separator = virtualPath.find(":/");
    if (separator == std::string::npos)
        throw std::runtime_error("Expected mount:/relative path: " + virtualPath);
    const auto mount = virtualPath.substr(0, separator);
    const auto relative = virtualPath.substr(separator + 2);
    // Reject platform-independent drive syntax, including paths authored on another OS.
    if (relative.find(':') != std::string::npos)
        throw std::runtime_error("Invalid virtual path: " + virtualPath);
    if (mount == "engine") {
        const ResourceLocator locator;
        if (relative.rfind("assets_public/", 0) == 0)
            return inside(locator.publicAsset(""), std::filesystem::u8path(relative.substr(14)));
        if (relative.rfind("shaders/", 0) == 0)
            return inside(locator.shaderDirectory(), std::filesystem::u8path(relative.substr(8)));
        throw std::runtime_error("Unknown engine resource namespace: " + virtualPath);
    }
    const auto found = mounts.find(mount);
    if (found == mounts.end()) throw std::runtime_error("Unknown project mount: " + mount);
    return inside(found->second, std::filesystem::u8path(relative));
}
}  // namespace azurerender
