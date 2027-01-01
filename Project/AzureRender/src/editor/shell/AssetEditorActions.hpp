#pragma once

#include "editor/panels/CorePanels.hpp"
#include "editor/shell/EditorNotifications.hpp"
#include "ui/localization/Localization.hpp"
#include <exception>
#include <utility>

namespace azurerender::asset_editor {
inline void focus(EditorSession& session, const std::string& panel) {
    auto& workspace = session.workspace();
    if (!workspace.offered(panel)) throw EditRejection(ui::tr("Editor panel unavailable"));
    if (!workspace.visible(panel) && !session.edit("workspace.panel", {{"id", panel}, {"visible", true}}))
        throw EditRejection(session.lastError());
    workspace.requestPanelFocus(panel);
}

inline std::string activate(EditorSession& session, const AssetEditorDescriptor& editor, nlohmann::json parameters) {
    const auto result = session.edit(editor.openOperation, std::move(parameters));
    if (!result) throw EditRejection(session.lastError());
    const auto panel = result.value.is_object() ? result.value.value("panelId", editor.panelId) : editor.panelId;
    if (!panel.empty()) focus(session, panel);
    return panel;
}

inline void reportFailure(CorePanelServices& services, const char* reason) {
    services.notifications.toasts.post("editor-open-error",
        std::string(ui::tr("Cannot open editor")) + "  " + ui::tr(reason), ui::StatusKind::Error);
}

inline void open(CorePanelServices& services, const AssetEditorDescriptor& editor, nlohmann::json parameters) {
    try {
        if (activate(services.session, editor, std::move(parameters)).empty())
            services.notifications.toasts.post("editor-opened",
                std::string(ui::tr("Editor opened")) + "  " + ui::tr(editor.label.c_str()));
    } catch (const std::exception& error) {
        reportFailure(services, error.what());
    }
}

inline void openComponent(CorePanelServices& services, const AssetEditorDescriptor& editor, const std::string& node) {
    open(services, editor, {{"node", node}});
}
} // namespace azurerender::asset_editor
