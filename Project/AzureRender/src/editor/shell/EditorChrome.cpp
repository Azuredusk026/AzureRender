#include "ui/localization/Localization.hpp"
#include "EditorChrome.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "resources/ResourceLocator.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include <imgui_internal.h>
#include <cmath>
#include "EditorNotifications.hpp"
#include "StudioMenus.hpp"
#include "StudioToolbar.hpp"
#include "StudioStatus.hpp"
namespace azurerender {
namespace {
constexpr ImGuiWindowFlags barFlags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize
    |ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoSavedSettings
    |ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse;

bool beginDialog(const char* title, ImGuiWindowFlags flags = ImGuiWindowFlags_AlwaysAutoResize) {
    ui::pushBoldFont();
    const bool visible = ImGui::BeginPopupModal(ui::tr(title), nullptr, flags);
    ui::popBoldFont();
    return visible;
}

#ifdef IMGUI_HAS_DOCK
// Only grow an untouched side dock. Lighting can wrap when space runs out,
// whereas the Inspector needs room for all three axes on the same line.
enum class SideContent { ToolTab, WrappingRows, PropertyGrid };
void fitSideTab(const char* anchor, float originalWidth, float dpi,
                SideContent content = SideContent::ToolTab, float rowWidth = 0.F) {
    const auto* home = ImGui::FindWindowByName(anchor);
    auto* dock = home ? home->DockNode : nullptr;
    if (!dock || !dock->ParentNode || dock->ParentNode->SplitAxis != ImGuiAxis_X ||
        dock->IsCentralNode() || std::abs(dock->Size.x - originalWidth) > 2.F) return;
    const auto* tab = dock->VisibleWindow;
    if (!tab || !tab->Active || tab->SkipItems) return;
    float target;
    if (content == SideContent::PropertyGrid) {
        if (tab != home) return;
        const auto metrics = ui::UiMetrics::fromScale(dpi);
        const float fields = 3 * 42.F * dpi + 2 * metrics.axisSpacing;
        target = std::ceil(fields / .66F) + 2 * (metrics.componentInset + tab->WindowPadding.x)
                 + tab->ScrollbarSizes.x;
        // Respect the compact layout's minimum image before moving a splitter.
        const auto* scene = ImGui::FindWindowByName("###viewport");
        if (scene && scene->DockNode && scene->DockNode->IsCentralNode()) {
            const float available = ImGui::GetMainViewport()->Size.x;
            const float minimum = std::max(484.F, std::min(484.F * dpi, available * .60F));
            target = std::min(target, dock->Size.x + scene->DockNode->Size.x - minimum);
        }
    } else if (content == SideContent::WrappingRows) {
        if (tab != home || tab->ScrollMax.y <= 0.F) return;
        target = rowWidth * dpi + 2.F * tab->WindowPadding.x + ImGui::GetStyle().ScrollbarSize;
    } else {
        if (tab == home) return;
        const float used = tab->DC.CursorMaxPos.x - tab->Pos.x + tab->WindowPadding.x + tab->ScrollbarSizes.x;
        if (used <= dock->Size.x + 2.F) return;
        target = used + 12.F * dpi;
    }
    auto* parent = dock->ParentNode;
    auto* sibling = parent->ChildNodes[parent->ChildNodes[0] == dock ? 1 : 0];
    const float maxWidth = std::min(340.F * dpi, parent->Size.x * .32F);
    const float extra = std::min(std::min(target, maxWidth) - dock->Size.x,
                                 sibling->Size.x - 484.F);
    if (extra <= 2.F) return;
    dock->SizeRef.x = dock->Size.x + extra;
    sibling->SizeRef.x = sibling->Size.x - extra;
    ImGui::MarkIniSettingsDirty();
}

// A short Project list and the authoring tools share one bottom node. Adjust
// only the stock split. Once the user drags it, leave their height untouched.
void fitBottomTab(const EditorWorkspaceLayout& layout, float dpi) {
    auto* home = ImGui::FindWindowByName("###assets");
    auto* dock = home ? home->DockNode : nullptr;
    auto* parent = dock ? dock->ParentNode : nullptr;
    if (!parent || parent->SplitAxis != ImGuiAxis_Y || parent->ChildNodes[1] != dock ||
        !parent->ChildNodes[0]->IsCentralNode() || !dock->VisibleWindow) return;

    const float normal = std::round(layout.bottom);
    const float splitter = ImGui::GetStyle().DockingSeparatorSize;
    auto* scene = parent->ChildNodes[0];
    // Keep the viewport image at its 270 px minimum. A sibling tool tab can
    // instead use the compact authoring height, leaving room for a second row.
    const float center = scene->VisibleWindow == ImGui::FindWindowByName("###viewport") ?
        270.F : std::min(270.F, 240.F * dpi);
    const float capacity = parent->Size.y - center - ImGui::GetFrameHeight() - splitter;
    const auto height = [&](float preferred) {
        return std::round(std::max(normal, std::min(capacity, preferred * dpi)));
    };
    const float mixer = height(400), animation = height(240);
    const auto matches = [&](float value) { return std::abs(value - dock->Size.y) <= 2; };
    const auto key = ImHashStr("##automaticBottomHeight");
    const auto previous = home->StateStorage.GetFloat(key, 0);
    if (!matches(normal) && !matches(previous)) {
        // Resizing the client can recreate the ImGui context. SizeRef keeps
        // the split's original dimensions even when the new host is shorter.
        const float original = scene->SizeRef.y + dock->SizeRef.y + splitter +
                               layout.menu + layout.toolbar + layout.status;
        if (previous != 0 || (!matches(mixer) && !matches(animation) &&
            !matches(EditorWorkspace::layout(parent->Size.x, original, dpi).bottom))) return;
    }

    const auto* active = dock->VisibleWindow;
    const float target = active == ImGui::FindWindowByName("###audio-mixer") ? mixer :
                         active == ImGui::FindWindowByName("###animation") ? animation : normal;
    home->StateStorage.SetFloat(key, target);
    if (matches(target)) return;
    scene->SizeRef.y = scene->Size.y + dock->Size.y - target;
    dock->SizeRef.y = target;
    ImGui::MarkIniSettingsDirty();
}
#endif

bool openTutorial(EditorSession& session, const char* filename) {
    const auto relative = std::filesystem::path("docs/tutorials") / filename;
    try {
        const ResourceLocator resources;
        for (const auto& root : resources.searchRoots()) {
            const auto path = root / relative;
            std::error_code error;
            if (!std::filesystem::is_regular_file(path, error)) continue;
            const auto open = ImGui::GetPlatformIO().Platform_OpenInShellFn;
            const bool opened = open && open(ImGui::GetCurrentContext(), path.u8string().c_str());
            if (opened) session.log(std::string(ui::tr("已打开本地教程")) + " " + path.u8string());
            else RuntimeDiagnostics::instance().error("editor", DiagnosticCode::Runtime,
                std::string(ui::tr("无法打开本地教程")) + " " + path.u8string());
            return opened;
        }
        session.log(std::string(ui::tr("找不到本地教程")) + " " + relative.u8string());
    } catch (const std::filesystem::filesystem_error& error) {
        session.log(error.what());
    }
    return false;
}

// Keep the first steps available even on machines without a Markdown application.
void quickStart(EditorSession& session, const EditorChrome::HelpItem& guide, float dpi,
                const EditorChrome::Observer& observe) {
    const auto* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Always, {.5F, .5F});
    ImGui::SetNextWindowSize({std::min(550.F*dpi, viewport->WorkSize.x*.92F), 0});
    if (!beginDialog(guide.label, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) return;
    ImGui::SetNextWindowSizeConstraints({0, 0}, {viewport->WorkSize.x, viewport->WorkSize.y*.68F});
    if (ImGui::BeginChild("##guide", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding)) {
        const auto section = [](const char* title, const char* text) {
            ImGui::Spacing();
            ui::pushBoldFont();
            ImGui::TextColored(ui::ThemeTokens::dark().selectedText, "%s", ui::tr(title));
            ui::popBoldFont();
            ImGui::TextWrapped("%s", ui::tr(text));
            ImGui::Spacing();
        };
        section("打开或新建项目",
                "从文件菜单打开项目。新建时，Empty 3D 提供空场景，Empty 2D 提供画布与正交相机。");
        section("编辑场景",
                "在物体菜单中添加对象。选中左侧层级中的对象，在右侧编辑属性。按 F2 改名，按回车或点击别处提交，按 Esc 取消。");
        section("导入与查找",
                "从资源菜单导入文件，在底部资源浏览器中查看。按 Ctrl+K 搜索命令、面板、对象和资源。");
        section("预览与排查",
                "用中间的播放按钮开始或停止预览。暂停后可单步运行。点击底部日志栏的任意位置，打开控制台。");
        section("保存与发布",
                "按 Ctrl+S 保存当前文档，按 Ctrl+Shift+S 全部保存。在文件菜单中选择“构建与发布…”。");
    }
    ImGui::EndChild();
    ImGui::Separator();
    const bool local = ui::button(ui::tr("打开本地教程（旧版菜单）"));
    observe("guide.local");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("关闭")));
    if (ui::button(ui::tr("关闭"), {ui::ButtonVariant::Primary}) || local ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    observe("guide.close");
    ImGui::EndPopup();
    if (local) {
        if (openTutorial(session, guide.filename)) observe("help.opened");
        else ImGui::OpenPopup(ui::tr("无法打开本地教程"));
    }
}

void shortcutOverview(EditorSession& session, EditorWorkspace& workspace, float dpi, const EditorChrome::Observer& observe) {
    const auto* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetWorkCenter(), ImGuiCond_Appearing, {.5F, .5F});
    ImGui::SetNextWindowSize({std::min(460.F * dpi, vp->WorkSize.x * .92F), 0});
    if (!beginDialog("快捷键总览")) return;

    const float height = std::min(17.F * ImGui::GetTextLineHeightWithSpacing(), vp->WorkSize.y * .6F);
    if (ImGui::BeginChild("##shortcuts", {0, height})) {
        const auto row = [](const char* binding, const char* action) {
            ImGui::TextUnformatted(binding);
            ImGui::SameLine(ImGui::GetWindowWidth() * .46F);
            ImGui::TextWrapped("%s", ui::tr(action));
        };
        ImGui::SeparatorText(ui::tr("全局快捷键"));
        row("Ctrl+K", "命令面板");
        row("Ctrl+S", "保存");
        row("Ctrl+Shift+S", "全部保存");
        row("Ctrl+Z", "撤销");
        row("Ctrl+Y", "重做");
        row("Ctrl+P", "运行或停止");
        ImGui::SeparatorText(ui::tr("层级与场景视口"));
        const auto scene = [&](const char* key, const char* action) {
            row(session.settings().get(key).get<std::string>().c_str(), action);
        };
        scene("editor.shortcuts.select", "View Tool");
        scene("editor.shortcuts.move", "移动");
        scene("editor.shortcuts.rotate", "旋转");
        scene("editor.shortcuts.scale", "缩放");
        scene("editor.shortcuts.frame", "聚焦选择");
        row("F2", "重命名");
        row("Ctrl+C", "复制对象子树");
        row("Ctrl+V", "粘贴对象子树");
        row("Ctrl+D", "创建副本");
        row("Delete", "删除选中项");
        ImGui::SeparatorText(ui::tr("视口导航"));
        row("0", "切换视口观察模式");
        row(ui::tr("右键拖动"), "飞行视角");
        row("WASD / E / Q", "飞行时移动、上升、下降");
        row("Shift", "飞行加速");
        row(ui::tr("右键加滚轮"), "调整飞行速度");
        row(ui::tr("Alt 加左键"), "环绕");
        row(ui::tr("中键"), "平移");
        row(ui::tr("滚轮"), "缩放");
    }
    ImGui::EndChild();
    const bool preferences = ui::button(ui::tr("个人偏好…"));
    observe("shortcuts.preferences");
    ImGui::SameLine();
    if (ui::button(ui::tr("关闭"), {ui::ButtonVariant::Primary}) || preferences ||
        ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    observe("shortcuts.close");
    ImGui::EndPopup();
    if (preferences) {
        workspace.showSettings(EditorSettingsPage::Preferences);
        ImGui::SetWindowFocus(ui::tr("设置###settings"));
    }
}
}
bool EditorChrome::enabled(EditorSession& s,EditorCommand command) {
    switch(command) {
    case EditorCommand::Play:case EditorCommand::Simulate:return !s.playing()&&!s.building();
    case EditorCommand::Pause:return s.runtime()&&s.runtime()->state()==RuntimeLifecycle::State::Running;
    case EditorCommand::Resume:case EditorCommand::Step:return s.runtime()&&s.runtime()->state()==RuntimeLifecycle::State::Paused;
    case EditorCommand::Stop:return s.playing();
    case EditorCommand::Undo:return !s.playing()&&!s.building()&&s.context().canUndo();
    case EditorCommand::Redo:return !s.playing()&&!s.building()&&s.context().canRedo();
    case EditorCommand::Save:case EditorCommand::Reload:return !s.playing()&&!s.building();
    default:return true;
    }
}
const char* EditorChrome::disabledReason(EditorSession& s, EditorCommand command) {
    if (enabled(s, command)) return nullptr;
    if (s.building()) return ui::tr("请等待发布任务结束。");
    if (command == EditorCommand::Pause && s.runtime() &&
        s.runtime()->state() == RuntimeLifecycle::State::Paused) return ui::tr("预览已暂停。");
    switch (command) {
    case EditorCommand::Step: case EditorCommand::Resume: return ui::tr("先运行并暂停预览。");
    case EditorCommand::Pause: case EditorCommand::Stop: return ui::tr("请先运行或模拟场景。");
    case EditorCommand::Undo: if (!s.playing()) return ui::tr("没有可撤销的操作。"); break;
    case EditorCommand::Redo: if (!s.playing()) return ui::tr("没有可重做的操作。"); break;
    default: break;
    }
    return ui::tr("请先停止预览。");
}
std::string EditorChrome::panelLabel(EditorSession& session, const EditorPanelState& panel) {
    if (panel.id == "assistance" && !session.modelAvailable()) return "配置内容辅助…";
    return panel.title.substr(0, panel.title.find("###"));
}
std::string EditorChrome::windowTitle(const EditorContext& context, bool pluginDirty) {
    if (!context.isProject()) return "Azure Studio";
    const auto scene = context.scenePath().stem().u8string();
    return context.project().name + " - " + (scene.empty() ? context.scene().sceneId : scene)
        + (context.dirty() || pluginDirty ? " •" : "") + " — Azure Studio";
}

void EditorChrome::resetLayout(EditorSession& session) {
    static_cast<void>(session.execute(EditorCommand::ResetLayout));
}

void EditorChrome::draw(EditorSession& s, EditorWorkspace& workspace, float dpi, const Observer& observe,
                        EditorNotifications* notifications, EditorActions* actions, AssetBrowserPanel* assets,
                        bool sampling) {
    const auto* vp = ImGui::GetMainViewport();
    const auto layout = EditorWorkspace::layout(vp->Size.x, vp->Size.y, dpi, s.settings().get("editor.compact").get<bool>());
    const auto* help = actions ? actions->consumeHelp() : nullptr;
    bool packages = false;
    const auto theme = ui::ThemeTokens::dark();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize({vp->Size.x, layout.menu});
    {
        ui::ScopedStyle bar;
        bar.variable(ImGuiStyleVar_WindowMinSize, {1,1})
           .variable(ImGuiStyleVar_WindowBorderSize, 0)
           .variable(ImGuiStyleVar_WindowRounding, 0)
           .variable(ImGuiStyleVar_FramePadding, {8.F*dpi, (layout.menu-ImGui::GetFontSize())*.5F})
           .variable(ImGuiStyleVar_ItemSpacing, {10.F*dpi, ImGui::GetStyle().ItemSpacing.y});
        ImGui::Begin("###editor-menu", nullptr, barFlags | ImGuiWindowFlags_MenuBar);
        studio::Menus{s, workspace, observe, actions, assets, notifications}.draw(help, packages);
    }
    const char* requestedPopup = packages ? ui::tr("包管理器") : nullptr;
    // The menu closes on selection. Keep dialogs scoped to its persistent host window.
    if (help) requestedPopup = ui::tr(help->label);
    if (requestedPopup) ImGui::OpenPopup(requestedPopup);
    for (const auto& entry : helpItems)
        if (entry.filename) quickStart(s, entry, dpi, observe);
    shortcutOverview(s, workspace, dpi, observe);
    if (beginDialog("无法打开本地教程")) {
        ImGui::PushTextWrapPos(400.F * dpi);
        ImGui::TextUnformatted(ui::tr("请在日志中查看教程路径，检查安装文件和 Markdown 默认应用。"));
        ImGui::PopTextWrapPos();
        if (ui::button(ui::tr("关闭")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        observe("help.error.close");
        ImGui::EndPopup();
    }
    const auto closeDialog = [&](const char* id) {
        if (ui::button(ui::tr("关闭")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        observe(id);
        ImGui::EndPopup();
    };
    if (beginDialog("关于 Azure Studio")) {
        ui::pushBoldFont(23);
        ImGui::TextColored(theme.selectedText, "Azure Studio");
        ui::popBoldFont();
        ImGui::TextUnformatted(ui::tr("实时场景编辑器"));
        ImGui::TextDisabled("Vulkan  ·  Dear ImGui %s", ImGui::GetVersion());
        ImGui::Separator();
        closeDialog("about.close");
    }
    if (beginDialog("包管理器")) {
        ImGui::SeparatorText(ui::tr("当前项目已启用的包"));
        const auto result = s.edit("plugin.describe");
        if (result && result.value.contains("active") && !result.value.at("active").empty()) {
            for (const auto& id : result.value.at("active"))
                ImGui::BulletText("%s", studio::packageLabel(id.get<std::string>()).c_str());
        } else ImGui::TextDisabled("%s", ui::tr("未启用任何包"));
        ImGui::TextDisabled("%s", ui::tr("通过项目清单管理包，重新打开项目后生效。"));
        closeDialog("packages.close");
    }
    ImGui::End();

    ImGui::SetNextWindowPos({vp->Pos.x, vp->Pos.y + layout.menu});
    ImGui::SetNextWindowSize({vp->Size.x, layout.toolbar});
    {
        ui::ScopedStyle bar;
        bar.variable(ImGuiStyleVar_WindowMinSize, {1,1})
           .variable(ImGuiStyleVar_WindowPadding, {0,0})
           .variable(ImGuiStyleVar_WindowBorderSize, 0)
           .variable(ImGuiStyleVar_WindowRounding, 0)
           .color(ImGuiCol_WindowBg, s.playing() ? theme.selected : theme.toolbar);
        ImGui::Begin("###editor-toolbar", nullptr, barFlags);
    }
    const float edge = ImGui::GetWindowPos().y + ImGui::GetWindowHeight();
    ImGui::GetWindowDrawList()->AddRectFilled({vp->Pos.x, edge - 1}, {vp->Pos.x + vp->Size.x, edge},
                                              ImGui::GetColorU32(theme.toolbarEdge));
    studio::drawToolbar(s, actions, notifications, sampling, dpi, observe);
    ImGui::End();
}

void EditorChrome::status(EditorSession& s, float dpi, const Observer& observe, const Observer& openConsole,
                          EditorNotifications* notifications) {
    const auto* vp = ImGui::GetMainViewport();
#ifdef IMGUI_HAS_DOCK
    const bool lighting = s.workspace().visible("environment");
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const auto layout = EditorWorkspace::layout(vp->Size.x, vp->Size.y, dpi, s.settings().get("editor.compact").get<bool>());
        fitBottomTab(layout, dpi);
        fitSideTab("###inspector", layout.right, dpi, SideContent::PropertyGrid);
        if (!s.toolGroups().empty()) {
            fitSideTab("###outliner", layout.left, dpi);
            fitSideTab("###inspector", layout.right, dpi);
        }
        if (lighting) {
            // EnvironmentPanel uses a 117/86 dp label and requires more than 96 dp for the field.
            const float label = ui::language() == ui::Language::English ? 117.F : 86.F;
            fitSideTab("###environment", layout.right, dpi, SideContent::WrappingRows, label + 97.F);
        }
    }
#endif
    const auto height = ui::UiMetrics::fromScale(dpi).statusHeight;
    ImGui::SetNextWindowPos({vp->Pos.x, vp->Pos.y + vp->Size.y - height});
    ImGui::SetNextWindowSize({vp->Size.x, height});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0,0});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1,1});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::ThemeTokens::dark().recessed);
    ImGui::Begin("###editor-status", nullptr, barFlags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);
    const auto tasks = s.tasks().report();
    if (notifications) notifications->tasks(tasks);
    const auto log = studio::LogSummary::current();
    const bool clicked = studio::logButton(log, {vp->Size.x, height}, dpi);
    observe("status.console");
    if (clicked) openConsole({});
    ImGui::End();
}
}
#else
namespace azurerender {
void EditorChrome::draw(EditorSession&,EditorWorkspace&,float,const Observer&,EditorNotifications*,EditorActions*,AssetBrowserPanel*,bool){}
void EditorChrome::status(EditorSession&,float,const Observer&,const Observer&,EditorNotifications*){}
}
#endif
