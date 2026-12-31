#pragma once

#include "CommandPalette.hpp"
#include "EditorChrome.hpp"
#include "HierarchyClipboard.hpp"
#include "editor/input/EditorInputRouter.hpp"
#include <utility>

namespace azurerender {

// Per editor window. Menu items, scene shortcuts and palette results all use
// the active session, including its document history and command guards.
class EditorActions {
    struct Command {
        EditorCommand value;
        const char* id;
        const char* label;
        const char* keys = "";
    };
    struct Tool {
        const char* id;
        const char* label;
        const char* setting;
        int mode;
    };
    inline static constexpr Tool tools_[] = {
        {"viewport.move", "移动工具", "editor.shortcuts.move", 0},
        {"viewport.rotate", "旋转工具", "editor.shortcuts.rotate", 1},
        {"viewport.scale", "缩放工具", "editor.shortcuts.scale", 2},
        {"viewport.select", "选择工具", "editor.shortcuts.select", 3},
    };
    inline static constexpr Command commands_[] = {
        {EditorCommand::Save, "document.save", "保存场景", "Ctrl+S"},
        {EditorCommand::Undo, "history.undo", "撤销", "Ctrl+Z"},
        {EditorCommand::Redo, "history.redo", "重做", "Ctrl+Y"},
        {EditorCommand::Capture, "viewport.capture", "捕获视口"},
        {EditorCommand::Play, "preview.play", "运行", "Ctrl+P"},
        {EditorCommand::Simulate, "preview.simulate", "模拟"},
        {EditorCommand::Pause, "preview.pause", "暂停"},
        {EditorCommand::Resume, "preview.resume", "继续"},
        {EditorCommand::Step, "preview.step", "单步"},
        {EditorCommand::Stop, "preview.stop", "停止", "Ctrl+P"},
        {EditorCommand::Reload, "document.reload", "重新加载场景"},
        {EditorCommand::ReloadAssets, "assets.reload", "重新加载资源"},
        {EditorCommand::ResetLayout, "workspace.reset", "重置布局"}
    };

public:
    EditorActions(EditorSession& session, EditorNotifications& notifications, std::function<void()> rename)
        : session_(session), notifications_(notifications), rename_(std::move(rename)) {}

    HierarchyClipboard clipboard;
    CommandPalette palette;
    bool newProjectRequested = false;

    const EditorChrome::HelpItem* consumeHelp() { return std::exchange(help_, nullptr); }

    void focusPanel(const std::string& id) {
        auto& workspace = session_.workspace();
        if (workspace.offered(id) && (workspace.visible(id) || edit("workspace.panel", {{"id", id}, {"visible", true}})))
            focus_ = id;
    }

    void saveAll() {
        if (const auto* reason = EditorChrome::disabledReason(session_, EditorCommand::Save)) {
            notifications_.toasts.post("save-error", reason, ui::StatusKind::Warning);
            return;
        }
        // Each tab keeps its own version and undo history. Stop at the first failed write.
        for (const auto& doc : session_.documents().describe(session_.context().documentId(), false))
            if (doc.at("dirty") && !edit("document.save", {{"id", doc.at("id")}})) return;
        notifications_.toasts.post("saved-all", ui::tr("所有场景已保存"));
    }

    void invoke(const std::string& operation) {
        execute({PaletteKind::Command, operation, {}, {}, {}});
    }

    bool consumeFocus(std::string_view id) {
        if (focus_ != id) return false;
        focus_.clear();
        return true;
    }

    bool route(const EditorInputEvent& event, bool gameInput) {
        const auto& io = ImGui::GetIO();
        if (event.text || event.modal || event.navigating || gameInput || io.AppFocusLost ||
            io.KeyAlt || io.KeySuper || session_.gizmo().active()) return false;
        if (io.KeyShift) {
            if (!event.ctrl || event.key != "S") return false;
            saveAll();
            return true;
        }
        if (event.ctrl && event.key == "K") palette.requestOpen();
        else if (!event.scene || event.playing || event.building) return false;
        else if (!event.ctrl && event.key == "F2") rename();
        else if (event.ctrl && event.key == "C") clipboard.copy(session_, notifications_);
        else if (event.ctrl && event.key == "V") clipboard.paste(session_, notifications_);
        else return false;
        return true;
    }

    void draw(float dpi, const CommandPalette::Observer& observe) {
        const auto action = palette.draw(dpi, session_.context().documentId(),
            [this](auto& index) { populate(index); }, observe);
        if (action) execute(*action);
    }

private:
    EditorSession& session_;
    EditorNotifications& notifications_;
    std::function<void()> rename_;
    std::string focus_;
    const EditorChrome::HelpItem* help_ = nullptr;

    void populate(CommandSearch& index) {
        const auto& context = session_.context();
        auto& workspace = session_.workspace();
        const bool locked = session_.playing() || session_.building();
        const auto* lock = locked ? ui::tr("请先停止预览或等待发布结束。") : nullptr;
        const auto* selection = lock ? lock : context.selectedNodes().empty() ? ui::tr("请先选择对象。") : nullptr;
        const auto add = [&](const char* id, const std::string& title, const std::string& key = "",
                             const char* reason = nullptr) { index.add(PaletteKind::Command, id, title, key, reason); };
        for (const auto& command : commands_)
            add(command.id, command.label, command.keys, EditorChrome::disabledReason(session_, command.value));
        add("node.rename", "重命名", "F2", selection ? selection : context.selectedNodes().size() > 1 ?
            ui::tr("名称只能逐个修改，请只选择一个对象。") : nullptr);
        add("node.copy", "复制对象子树", "Ctrl+C", selection);
        add("node.paste", "粘贴对象子树", "Ctrl+V", lock ? lock :
            clipboard.hasData(session_) ? nullptr : ui::tr("请先复制当前场景中的对象。"));
        add("node.duplicate", "创建副本", "Ctrl+D", selection);
        add("node.delete", "删除选中项", "Delete", selection);
        add("viewport.frame-selection", "聚焦选择", session_.settings().get("editor.shortcuts.frame").get<std::string>(), selection);
        for (const auto& tool : tools_)
            add(tool.id, tool.label, session_.settings().get(tool.setting).get<std::string>(), lock);
        add("viewport.diagnostic-cycle", "切换视口观察模式", "0", lock ? lock :
            session_.viewportDiagnosticModes().size() < 2 ? ui::tr("当前渲染器不支持此模式") : nullptr);
        for (const auto& entry : EditorChrome::helpItems) add(entry.id, entry.label, ui::tr("帮助"));
        add("document.save-all", "全部保存", "Ctrl+Shift+S", EditorChrome::disabledReason(session_, EditorCommand::Save));
        add("settings.preferences", "个人偏好…");
        add("settings.project", "项目设置…");
        add("layout.authoring", "默认布局");
        add("layout.debugging", "调试布局");
        add("layout.workbench", "渲染管线工作台");

        const auto presets = session_.nodePresets().describe();
        for (const auto& preset : presets) {
            const auto id = preset.at("id").get<std::string>();
            index.add(PaletteKind::Command, "preset." + id,
                id == "empty" ? "创建空物体" : preset.at("label").get<std::string>(), ui::tr("创建对象"), lock);
        }
        for (const auto& panel : workspace.panels()) {
            if (!workspace.offered(panel.id)) continue;
            index.add(PaletteKind::Panel, panel.id, EditorChrome::panelLabel(session_, panel),
                      ui::tr(panel.visible ? "聚焦面板" : "打开面板"));
        }
        for (const auto& node : context.scene().nodes)
            index.add(PaletteKind::Node, node.id, node.name.empty() ? ui::tr("未命名对象") : node.name, ui::tr("聚焦对象"), lock);
        if (context.isProject()) {
            for (const auto& [id, record] : context.assets().records()) {
                const auto& path = record.virtualPath;
                const auto slash = path.rfind('/');
                index.add(PaletteKind::Asset, id, path.substr(slash + 1), path);
            }
        }
    }

    bool edit(const std::string& id, nlohmann::json args = nlohmann::json::object()) {
        if (session_.edit(id, std::move(args))) return true;
        notifications_.toasts.post("command-error", session_.lastError(), ui::StatusKind::Error);
        return false;
    }
    void rename() {
        if (session_.context().selectedNodes().size() == 1) {
            session_.workspace().setVisible("outliner", true);
            focus_ = "outliner";
        }
        rename_();
    }
    void execute(const PaletteItem& item) {
        const auto& id = item.id;
        auto& workspace = session_.workspace();
        if (item.kind == PaletteKind::Panel) {
            focusPanel(id);
            return;
        }
        if (item.kind == PaletteKind::Node || item.kind == PaletteKind::Asset) {
            const bool node = item.kind == PaletteKind::Node;
            if (edit("reference.reveal", {{"kind", node ? "node" : "asset"}, {"id", id}})) {
                focus_ = node ? "outliner" : "assets";
                workspace.setVisible(focus_, true);
            }
            return;
        }
        for (const auto& command : commands_) {
            if (command.id != id) continue;
            if (const char* reason = EditorChrome::disabledReason(session_, command.value))
                notifications_.toasts.post("command-disabled", reason, ui::StatusKind::Info);
            else if (command.value == EditorCommand::ResetLayout) EditorChrome::resetLayout(session_);
            else notifications_.execute(session_, command.value);
            return;
        }
        for (const auto& tool : tools_) {
            if (tool.id != id) continue;
            if (edit("viewport.gizmo-mode", {{"value", tool.mode}})) {
                workspace.setVisible("viewport", true);
                focus_ = "viewport";
            }
            return;
        }
        for (const auto& entry : EditorChrome::helpItems) {
            if (entry.id != id) continue;
            help_ = &entry;
            return;
        }
        if (id == "document.save-all") saveAll();
        else if (id == "node.rename") rename();
        else if (id == "node.copy") clipboard.copy(session_, notifications_);
        else if (id == "node.paste") clipboard.paste(session_, notifications_);
        else if (id == "settings.preferences" || id == "settings.project") {
            workspace.showSettings(id == "settings.project" ? EditorSettingsPage::Project : EditorSettingsPage::Preferences);
            focus_ = "settings";
        } else if (id.rfind("layout.", 0) == 0) edit("workspace.preset", {{"id", id.substr(7)}});
        else if (id.rfind("preset.", 0) == 0) {
            const auto* parent = session_.context().selectedNode();
            edit("node.create-preset", {{"preset", id.substr(7)}, {"parent", parent ? parent->id : std::string()}});
        } else edit(id);
    }
};
}
