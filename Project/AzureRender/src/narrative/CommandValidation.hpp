#pragma once

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <stdexcept>
#include <vector>

namespace azurerender::narrative {
class NarrativeCommandRegistry;

struct CommandIssue {
    std::string node, field, message;
};
std::vector<CommandIssue> inspectCommands(const nlohmann::json& graph,
                                          const NarrativeCommandRegistry& registry);

// Cross-node validation used by both authoring and playback. A regular
// dialogue line has a single implicit "in" port.
void validateCommands(const nlohmann::json& graph, const NarrativeCommandRegistry& registry);
std::string defaultInput(const nlohmann::json& node, const NarrativeCommandRegistry& registry);
} // namespace azurerender::narrative
