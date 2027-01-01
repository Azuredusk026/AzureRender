#pragma once
#include "CreationMenus.hpp"
#include "LayoutMenu.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "EditorActions.hpp"
#include "editor/panels/CorePanels.hpp"
#include <algorithm>
#include <initializer_list>
#include <string_view>

namespace azurerender::studio {
// Package identifiers stay stable for lookup. Only their human-readable names are translated.
inline std::string packageLabel(std::string id) {
    for (auto& c : id) if (c == '-' || c == '_' || c == '.') c = ' ';
    for (std::size_t first = 0; first < id.size();) {
        const auto next = id.find(' ', first);
        const auto length = (next == std::string::npos ? id.size() : next) - first;
        const auto letters = length <= 2 ? length : 1;
        for (std::size_t i = first; i < first + letters; ++i)
            if (id[i] >= 'a' && id[i] <= 'z') id[i] = static_cast<char>(id[i] - 'a' + 'A');
        if (next == std::string::npos) break;
        first = next + 1;
    }
    return ui::tr(id.c_str());
}

class Menus {
public:
    Menus(EditorSession& session, EditorWorkspace& workspace, const EditorChrome::Observer& observe,
          EditorActions* actions, AssetBrowserPanel* assets, EditorNotifications* notifications)
        : session_(session), workspace_(workspace), observe_(observe), actions_(actions), assets_(assets),
          notifications_(notifications) {}

    void draw(const EditorChrome::HelpItem*& help, bool& packages) {
        if (!ImGui::BeginMenuBar()) return;
        const auto* locked = session_.playing() || session_.building() ? ui::tr("请先停止预览或等待发布结束。") : nullptr;
        const auto focus = [&](const std::string& id) { show(id); };
        if (begin("File", "menu.File")) { file(locked); ImGui::EndMenu(); }
        if (begin("Edit", "menu.Edit")) { edit(locked); ImGui::EndMenu(); }
        if (begin("Assets", "menu.Assets", assets_ ? nullptr : ui::tr("当前窗口不支持此操作。"))) {
            assets_->drawAssetMenu(focus);
            ImGui::EndMenu();
        }
        if (begin("GameObject", "menu.GameObject", locked)) {
            objects(session_, observe_, focus);
            ImGui::EndMenu();
        }
        if (begin("Component", "menu.Component", locked)) {
            components(session_, observe_);
            ImGui::EndMenu();
        }
        if (begin("Window", "menu.View")) { window(packages); ImGui::EndMenu(); }
        if (begin("Help", "menu.Help")) {
            for (const auto& entry : EditorChrome::helpItems) {
                if (std::string_view(entry.id) == "menu.about") ImGui::Separator();
                if (item(entry.label, entry.id)) help = &entry;
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }

private:
    EditorSession& session_;
    EditorWorkspace& workspace_;
    const EditorChrome::Observer& observe_;
    EditorActions* actions_;
    AssetBrowserPanel* assets_;
    EditorNotifications* notifications_;

    bool begin(const char* label, const std::string& id, const char* lock = nullptr) const {
        const bool open = ImGui::BeginMenu(ui::tr(label), !lock);
        observe_(id);
        ui::disabledHint(lock != nullptr, lock);
        return open;
    }
    bool item(const char* label, const std::string& id, const char* key = nullptr,
              const char* lock = nullptr, bool selected = false) const {
        const bool clicked = ImGui::MenuItem(ui::tr(label), key, selected, !lock);
        observe_(id);
        ui::disabledHint(lock != nullptr, lock);
        return clicked;
    }
    void run(const char* label, const char* id, const char* key, EditorCommand command) {
        if (!item(label, id, key, EditorChrome::disabledReason(session_, command))) return;
        if (notifications_) notifications_->execute(session_, command);
        else static_cast<void>(session_.execute(command));
    }
    void show(const std::string& id) {
        if (actions_) actions_->focusPanel(id);
        else if (workspace_.offered(id)) workspace_.setVisible(id, true);
    }
    void file(const char* lock) {
        if (item("新建项目…", "menu.Projects", nullptr, lock)) {
            show("projects");
            if (actions_) actions_->newProjectRequested = true;
        }
        if (item("打开项目…", "menu.Open", nullptr, lock)) {
            const auto result = session_.edit("path.choose", {{"purpose", "project.open"},
                {"title", ui::tr("打开项目")}, {"directory", false}, {"extensions", {".azureproject"}}});
            if (result && !result.value.value("cancelled", true))
                session_.edit("project.open", {{"path", result.value.at("path")}});
        }
        if (begin("最近项目", "menu.recent", lock)) {
            const auto recent = session_.projects().recent();
            if (recent.empty()) ImGui::TextDisabled("%s", ui::tr("暂无最近项目"));
            menuPage(recent.size(), [&](std::size_t index) {
                const auto& project = recent[index];
                const auto& path = project.at("path").get_ref<const std::string&>();
                ImGui::PushID(path.c_str());
                const bool available = project.at("available").get<bool>();
                if (ImGui::MenuItem(project.at("name").get_ref<const std::string&>().c_str(), nullptr, false, available))
                    session_.edit("project.open", {{"path", path}});
                observe_("menu.recent." + std::to_string(index));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                    ImGui::SetTooltip("%s", available ? path.c_str() : ui::tr("请先重新定位项目文档。"));
                ImGui::PopID();
            });
            ImGui::EndMenu();
        }
        ImGui::Separator();
        run("保存", "save", "Ctrl+S", EditorCommand::Save);
        if (item("全部保存", "menu.save-all", "Ctrl+Shift+S", actions_ ?
                EditorChrome::disabledReason(session_, EditorCommand::Save) : ui::tr("当前窗口不支持此操作。")))
            actions_->saveAll();
        ImGui::Separator();
        if (item("Build Settings", "build", nullptr, session_.context().isProject() ? nullptr : ui::tr("请先打开项目。")))
            show("build");
        ImGui::Separator();
        if (item("退出", "menu.exit")) session_.edit("document.close");
    }
    void edit(const char* lock) {
        run("撤销", "menu.Undo", "Ctrl+Z", EditorCommand::Undo);
        run("重做", "menu.Redo", "Ctrl+Y", EditorCommand::Redo);
        ImGui::Separator();
        const auto* unavailable = !actions_ ? ui::tr("当前窗口不支持此操作。") : lock;
        const auto* needObject = unavailable ? unavailable :
            session_.context().selectedNodes().empty() ? ui::tr("请先选择对象。") : nullptr;
        const auto* needCopy = unavailable ? unavailable :
            actions_->clipboard.hasData(session_) ? nullptr : ui::tr("请先复制当前场景中的对象。");
        if (item("复制", "menu.copy", "Ctrl+C", needObject)) actions_->invoke("node.copy");
        if (item("粘贴", "menu.paste", "Ctrl+V", needCopy)) actions_->invoke("node.paste");
        if (item("创建副本", "menu.duplicate", "Ctrl+D", needObject)) actions_->invoke("node.duplicate");
        if (item("删除", "menu.delete", "Delete", needObject)) actions_->invoke("node.delete");
        ImGui::Separator();
        if (item("Preferences", "menu.preferences")) {
            workspace_.settingsCategory = EditorSettingsPage::Preferences;
            show("settings");
        }
        if (item("Project Settings", "menu.project-settings", nullptr,
                 session_.context().isProject() ? nullptr : ui::tr("请先打开项目。"))) {
            workspace_.settingsCategory = EditorSettingsPage::Project;
            show("settings");
        }
    }
    void panel(const std::string& id, bool toggle) {
        const auto& panels = workspace_.panels();
        const auto it = std::find_if(panels.begin(), panels.end(), [&](const auto& p) { return p.id == id; });
        if (it == panels.end()) return;
        const auto title = EditorChrome::panelLabel(session_, *it) + "###" + id;
        if (item(title.c_str(), "panel." + id, nullptr, nullptr, it->visible)) {
            if (toggle && it->visible) session_.edit("workspace.panel", {{"id", id}, {"visible", false}});
            else show(id);
        }
    }
    void category(const char* label, const char* key, std::initializer_list<const char*> core = {}) {
        const auto& groups = session_.plugins().windowGroups();
        const auto group = groups.find(label);
        const bool contributions = group != groups.end() && !group->second.empty();
        const bool available = contributions || std::any_of(core.begin(), core.end(),
            [&](const char* id) { return workspace_.offered(id); });
        if (!begin(label, std::string("menu.window.") + key, available ? nullptr : ui::tr("No windows available")))
            return;
        for (const auto* id : core) panel(id, true);
        if (contributions) {
            if (core.size()) ImGui::Separator();
            for (const auto& id : group->second) panel(id, false);
        }
        ImGui::EndMenu();
    }
    void window(bool& packages) {
        if (item("Package Manager", "menu.packages")) {
            if (workspace_.offered("package-manager")) show("package-manager");
            else packages = true;
        }
        ImGui::Separator();
        category("General", "general", {"viewport", "outliner", "inspector", "assets", "console",
                                         "scripts", "prefabs", "assistance"});
        category("Rendering", "render", {"environment", "render-graph", "workbench-presets"});
        category("Animation", "animation", {"animation"});
        category("Audio", "audio");
        category("UI Toolkit", "ui");
        category("Narrative", "narrative");
        category("Effects", "effects");
        category("Analysis", "analysis", {"gameplay-debug", "capture", "problems", "ui-catalog"});
        ImGui::Separator();
        if (begin("Layouts", "menu.window.layout")) {
            layoutMenu(session_, observe_);
            ImGui::EndMenu();
        }
    }
};
} // namespace azurerender::studio
