#pragma once
#include <string>

namespace azurerender {
class EditorSession;
struct EditorPluginContext;
namespace narrative {
void registerDirectorPreview(EditorPluginContext&);
void playDirectorFrom(EditorSession&, const std::string& node, double seconds);
} // namespace narrative
} // namespace azurerender
