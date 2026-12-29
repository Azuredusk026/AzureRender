#pragma once

#include "extensions/ExtensionFactories.hpp"
#include "extensions/IEditorPanel.hpp"
#include "extensions/IEditorPlugin.hpp"

namespace azurerender {
using EditorPluginRegistry = ExtensionRegistry<IEditorPlugin>;
using EditorPanelRegistry = ExtensionRegistry<IEditorPanel>;
} // namespace azurerender
