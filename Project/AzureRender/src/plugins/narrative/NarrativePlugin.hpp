#pragma once

#include "extensions/ExtensionRegistry.hpp"

namespace azurerender::narrative {
class EditorStageBindings;
struct AuthoringBindings;
void registerPlugin(EditorPluginRegistry&);
void registerPlugin(EditorPluginRegistry&, EditorStageBindings);
void registerPlugin(EditorPluginRegistry&, AuthoringBindings);

// Convenience for a host embedding just this editor plugin.
inline EditorPluginRegistry catalog() {
    EditorPluginRegistry result;
    registerPlugin(result);
    return result;
}
} // namespace azurerender::narrative
