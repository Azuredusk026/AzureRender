#pragma once
#include "editor/EditorSession.hpp"
#include "editor/EditorWorkspace.hpp"
#include <functional>
namespace azurerender {
class EditorNotifications;
class EditorActions;
class AssetBrowserPanel;
class EditorChrome {
public:
    using Observer=std::function<void(const std::string&)>;
    struct HelpItem {
        const char* id;
        const char* label;
        const char* filename;
    };
    inline static constexpr HelpItem helpItems[] = {
        {"menu.interface", "快速入门文档", "editor-interface.md"},
        {"menu.shortcuts", "快捷键总览", nullptr},
        {"menu.about", "关于 Azure Studio", nullptr},
    };
    static std::string windowTitle(const EditorContext&, bool pluginDirty = false);
    static void resetLayout(EditorSession&);
    static const char* disabledReason(EditorSession&, EditorCommand);
    static bool enabled(EditorSession&,EditorCommand);
    static std::string panelLabel(EditorSession&, const EditorPanelState&);
    static void draw(EditorSession&,EditorWorkspace&,float,const Observer&,EditorNotifications* = nullptr,
                     EditorActions* actions = nullptr, AssetBrowserPanel* assets = nullptr, bool sampling = false);
    static void status(EditorSession&,float,const Observer&,const Observer& openTask,EditorNotifications* = nullptr);
};
}
