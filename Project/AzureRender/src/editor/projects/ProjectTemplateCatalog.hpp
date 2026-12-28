#pragma once

#include <filesystem>
#include <string>
#include <vector>
#include <nlohmann/json_fwd.hpp>

namespace azurerender {

struct ProjectTemplate {
    enum class Kind { Scene, Game, Directory };
    Kind kind;
    std::string id, label, description, labelEn, descriptionEn;
    std::filesystem::path directory;
};

// Construct once per editor process. Both creation surfaces and the command
// registry read this immutable snapshot. Only the service sees source paths.
class ProjectTemplateCatalog final {
public:
    explicit ProjectTemplateCatalog(const std::vector<std::filesystem::path>& resourceRoots);
    static const ProjectTemplateCatalog& current();
    const std::vector<ProjectTemplate>& entries() const noexcept { return entries_; }
    const ProjectTemplate& require(const std::string& id) const;
    const std::string& diagnostic() const noexcept { return diagnostic_; }
    nlohmann::json describe() const;

private:
    std::vector<ProjectTemplate> entries_;
    std::string diagnostic_;
};

} // namespace azurerender
