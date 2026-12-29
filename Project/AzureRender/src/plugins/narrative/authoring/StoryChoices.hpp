#pragma once
#include <nlohmann/json_fwd.hpp>

namespace azurerender::story {
// Apply a single list operation to an unpublished candidate. The source
// session validates references, types and chapter boundaries before writing.
void editChoice(const nlohmann::json& document, nlohmann::json& node,
                const nlohmann::json& request);
} // namespace azurerender::story
