#pragma once

#include <filesystem>
#include <string>
#include <nlohmann/json_fwd.hpp>

namespace azurerender {
class RuntimeLifecycle;
class SystemRegistry;

// One project target provides these hooks for both hosts. The legacy profile
// applies only to documents with no runtime section.
namespace application {
void createGameProject(const std::filesystem::path& directory, const std::string& name);
void registerProjectSystems(SystemRegistry& registry);
const nlohmann::json& legacyConfiguration();
void appendProjectObservations(RuntimeLifecycle& runtime, nlohmann::json& report);
} // namespace application
} // namespace azurerender
