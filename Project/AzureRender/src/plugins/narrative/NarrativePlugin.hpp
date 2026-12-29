#pragma once

#include "extensions/ExtensionRegistry.hpp"

namespace azurerender::narrative {
class EditorStageBindings;
void registerPlugin(EditorPluginRegistry&);
void registerPlugin(EditorPluginRegistry&, EditorStageBindings);

// Convenience for a host embedding just this editor plugin.
inline EditorPluginRegistry catalog() {
    EditorPluginRegistry result;
    registerPlugin(result);
    return result;
}
} // namespace azurerender::narrative
