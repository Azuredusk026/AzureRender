#pragma once
#include "editor/EditorSession.hpp"
#include "editor/EditorWorkspace.hpp"
#include <functional>
namespace azurerender {
class EditorNotifications;
class EditorChrome {
public:
    using Observer=std::function<void(const std::string&)>;
    struct HelpItem {
        const char* id;
        const char* label;
        const char* filename;
    };
    inline static constexpr HelpItem helpItems[] = {
        {"menu.interface", "编辑器界面说明", "editor-interface.md"},
        {"menu.tutorial", "首个游戏教程", "editor-first-game.md"},
        {"menu.shortcuts", "快捷键总览", nullptr},
    };
    static void resetLayout(EditorSession&);
    static const char* disabledReason(EditorSession&, EditorCommand);
    static bool enabled(EditorSession&,EditorCommand);
    static std::string panelLabel(EditorSession&, const EditorPanelState&);
    static void draw(EditorSession&,EditorWorkspace&,float,const Observer&,EditorNotifications* = nullptr,
                     const std::function<void()>& openCommands = {}, const HelpItem* help = nullptr);
    static void status(EditorSession&,float,const Observer&,const Observer& openTask,EditorNotifications* = nullptr);
};
}
