#pragma once

#include <filesystem>

namespace azurerender {

class Project;

// Resolves the optional mounted environment image during project loading.
[[nodiscard]] Project loadProjectWithRenderEnvironment(const std::filesystem::path& file,
                                                       std::filesystem::path& environment);

}  // namespace azurerender
