#include "gameplay/ProjectModule.hpp"
#include "runtime/Project.hpp"

namespace azurerender::application {

void createGameProject(const std::filesystem::path& directory, const std::string& name) {
    Project::create(directory, name);
}

void registerProjectSystems(SystemRegistry&) {}

const nlohmann::json& legacyConfiguration() {
    static const auto empty = Project::emptyRuntimeConfiguration();
    return empty;
}

void appendProjectObservations(RuntimeLifecycle&, nlohmann::json&) {}

} // namespace azurerender::application
