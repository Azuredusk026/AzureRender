#pragma once

namespace azurerender {
struct EditorPluginContext;

// Project lifetime. Installation only contributes to a candidate set. Shutdown
// also runs after a partially failed installation, in reverse dependency order.
class IEditorPlugin {
public:
    virtual ~IEditorPlugin() = default;
    virtual void install(EditorPluginContext&) = 0;
    virtual void shutdown() noexcept = 0;
};
} // namespace azurerender
