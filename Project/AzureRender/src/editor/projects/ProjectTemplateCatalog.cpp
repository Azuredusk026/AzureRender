#include "ProjectTemplateCatalog.hpp"
#include "resources/ResourceLocator.hpp"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>

namespace azurerender {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Kind = ProjectTemplate::Kind;

std::string text(const Json& entry, const char* key, std::size_t budget) {
    auto value = entry.at(key).get<std::string>();
    if (value.empty() || value.size() > budget || value.find("##") != std::string::npos ||
        std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32; }))
        throw std::invalid_argument(std::string("Invalid project template ") + key);
    return value;
}

std::vector<ProjectTemplate> load(const fs::path& file) {
    if (!fs::is_regular_file(file) || fs::is_symlink(file) || fs::file_size(file) > 65536)
        throw std::invalid_argument("Invalid project template catalog");
    std::ifstream input(file);
    const auto document = Json::parse(input);
    const auto& list = document.at("templates");
    if (!document.at("schemaVersion").is_number_integer() || document.at("schemaVersion") != 1 ||
        !list.is_array() || list.size() > 32)
        throw std::invalid_argument("Expected a version 1 project template catalog with up to 32 entries");

    const auto root = fs::canonical(file.parent_path());
    std::vector<ProjectTemplate> templates;
    std::set<std::string> names{"scene", "game"};
    for (const auto& item : list) {
        const auto id = text(item, "id", 64);
        if (id.front() == '-' || id.back() == '-' ||
            id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos ||
            !names.insert(id).second)
            throw std::invalid_argument("Invalid or duplicate project template id: " + id);
        const auto folder = root / id;
        if (!fs::is_directory(folder) || fs::is_symlink(folder) || fs::canonical(folder) != folder ||
            !fs::is_regular_file(folder / "project.azureproject") || !fs::is_directory(folder / "assets"))
            throw std::invalid_argument("Missing or linked project template: " + id);
        templates.push_back({Kind::Directory, id, text(item, "label", 96), text(item, "description", 512),
                             text(item, "labelEn", 96), text(item, "descriptionEn", 512), folder});
    }
    return templates;
}
} // namespace

ProjectTemplateCatalog::ProjectTemplateCatalog(const std::vector<fs::path>& resourceRoots)
    : entries_{{Kind::Scene, "scene", "场景项目", "包含可编辑场景与基础资源", "Scene inspection",
                "An editable scene with basic resources.", {}},
               {Kind::Game, "game", "可玩项目", "包含运行入口与游戏配置", "Playable game",
                "A playable project with its own startup level and game configuration.", {}}} {
    try {
        for (const auto& root : resourceRoots) {
            const auto file = root / "examples/project-templates.json";
            if (!fs::exists(file)) continue;
            const auto extra = load(file);
            entries_.insert(entries_.end(), extra.begin(), extra.end());
            return;
        }
    } catch (const std::exception& error) {
        // Leave the application-provided templates accessible. A damaged
        // installation must never silently substitute another resource root.
        diagnostic_ = error.what();
    }
}

const ProjectTemplateCatalog& ProjectTemplateCatalog::current() {
    static const ProjectTemplateCatalog catalog(ResourceLocator{}.searchRoots());
    return catalog;
}

const ProjectTemplate& ProjectTemplateCatalog::require(const std::string& id) const {
    for (const auto& entry : entries_) if (entry.id == id) return entry;
    throw std::invalid_argument("Unknown project template: " + id +
                                (diagnostic_.empty() ? "" : " (" + diagnostic_ + ")"));
}

nlohmann::json ProjectTemplateCatalog::describe() const {
    auto result = Json::array();
    for (const auto& entry : entries_)
        result.push_back({{"id", entry.id}, {"label", entry.label}, {"description", entry.description}});
    return result;
}

} // namespace azurerender
