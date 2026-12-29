#pragma once
#include <nlohmann/json_fwd.hpp>
namespace azurerender {
class EditorSession;
namespace story {
// Apply one declared operation to the active document's validated snapshot.
nlohmann::json patchNode(EditorSession& session, const nlohmann::json& parameters);
} // namespace story
} // namespace azurerender
