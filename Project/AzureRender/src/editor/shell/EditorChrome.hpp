#pragma once
#include "editor/EditorSession.hpp"
#include "editor/EditorWorkspace.hpp"
#include <functional>
namespace azurerender {
class EditorNotifications;
class EditorChrome {
public:
    using Observer=std::function<void(const std::string&)>;
    static const char* disabledReason(EditorSession&, EditorCommand);
    static bool enabled(EditorSession&,EditorCommand);
    static void draw(EditorSession&,EditorWorkspace&,float,const Observer&,EditorNotifications* = nullptr);
    static void status(EditorSession&,float,const Observer&,const Observer& openTask,EditorNotifications* = nullptr);
};
}
