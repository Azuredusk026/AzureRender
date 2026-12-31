#pragma once
#include "editor/plugins/EditorPluginUi.hpp"

namespace azurerender {
class EditorSession;

// Optional replacement for the two reserved menu and toolbar rows in edit mode.
struct IProjectToolbar {
    virtual ~IProjectToolbar() = default;
    virtual void draw(EditorSession&, const EditorPanelUi&) = 0;
};
}
