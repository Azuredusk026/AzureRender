#include "ui/localization/Localization.hpp"
#include "EditorChrome.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "editor/ui/ObjectCreationMenu.hpp"
#include "resources/ResourceLocator.hpp"
#include "ui/AppChrome.hpp"
#include "ui/BrandMark.hpp"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include "EditorNotifications.hpp"
namespace azurerender {
namespace {
constexpr ImGuiWindowFlags barFlags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize
    |ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoSavedSettings
    |ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse;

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
            session.log(std::string(ui::tr(opened ? "已打开本地教程" : "无法打开本地教程")) + " " + path.u8string());
            return opened;
        }
        session.log(std::string(ui::tr("找不到本地教程")) + " " + relative.u8string());
    } catch (const std::filesystem::filesystem_error& error) {
        session.log(error.what());
    }
    return false;
}

void shortcutOverview(EditorSession& session, EditorWorkspace& workspace, float dpi, const EditorChrome::Observer& observe) {
    const auto* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetWorkCenter(), ImGuiCond_Appearing, {.5F, .5F});
    ImGui::SetNextWindowSize({std::min(460.F * dpi, vp->WorkSize.x * .92F), 0});
    if (!ImGui::BeginPopupModal(ui::tr("快捷键总览"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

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
        row("Ctrl+Z", "撤销");
        row("Ctrl+Y", "重做");
        row("Ctrl+P", "运行或停止");
        ImGui::SeparatorText(ui::tr("层级与场景视口"));
        const auto scene = [&](const char* key, const char* action) {
            row(session.settings().get(key).get<std::string>().c_str(), action);
        };
        scene("editor.shortcuts.select", "选择");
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
void EditorChrome::resetLayout(EditorSession& session) {
    const auto& preset = session.workspace().presetId();
    if (session.study().studyChrome() && preset != "custom")
        session.edit("workspace.preset", {{"id", preset}});
    else static_cast<void>(session.execute(EditorCommand::ResetLayout));
}
void EditorChrome::draw(EditorSession& s, EditorWorkspace& workspace, float dpi, const Observer& observe,
                        EditorNotifications* notifications, const std::function<void()>& openCommands, const HelpItem* help) {
    const auto execute = [&](EditorCommand command) {
        if (notifications) notifications->execute(s, command);
        else static_cast<void>(s.execute(command));
    };
    const auto* vp=ImGui::GetMainViewport();const auto layout=EditorWorkspace::layout(vp->Size.x,vp->Size.y,dpi,s.settings().get("editor.compact").get<bool>());
    const bool studyChrome = s.study().studyChrome();
    const auto publishPanel = [&] {
        if (!workspace.visible("build")) s.edit("workspace.panel", {{"id", "build"}, {"visible", true}});
        ImGui::SetWindowFocus(ui::tr("发布项目###build"));
    };
    ImGui::SetNextWindowPos(vp->Pos);ImGui::SetNextWindowSize({vp->Size.x,layout.menu});
    ImGui::Begin(ui::tr("Menu###editor-menu"),nullptr,barFlags|ImGuiWindowFlags_MenuBar);
    const char* requestedPopup = nullptr;
    if(ImGui::BeginMenuBar()) {
        ui::brandMark(ImGui::GetFontSize());ImGui::SameLine();ImGui::TextUnformatted("AzureRender");
        auto item=[&](const char* label,const char* shortcut,EditorCommand command){
            const auto* name = command == EditorCommand::Reload ? ui::tr("重新加载场景") : ui::tr(label);
            if (ImGui::MenuItem(name, shortcut, false, enabled(s, command))) {
                if (command == EditorCommand::ResetLayout) resetLayout(s);
                else execute(command);
            }
            ui::disabledHint(!enabled(s,command), disabledReason(s,command));
            observe(std::string("menu.")+label);
        };
        if(ImGui::BeginMenu(ui::tr("文件"))){if(ImGui::MenuItem(ui::tr("项目中心…")))workspace.setVisible("projects",true);observe("menu.Projects");item("Save","Ctrl+S",EditorCommand::Save);item("Reload",nullptr,EditorCommand::Reload);ImGui::EndMenu();}observe("menu.File");
        if(ImGui::BeginMenu(ui::tr("编辑"))){
            if (openCommands) {
                if (ImGui::MenuItem(ui::tr("命令面板…"), "Ctrl+K")) openCommands();
                observe("menu.commands");
                ImGui::Separator();
            }
            item("Undo","Ctrl+Z",EditorCommand::Undo);item("Redo","Ctrl+Y",EditorCommand::Redo);item("Reload Assets",nullptr,EditorCommand::ReloadAssets);
            ImGui::Separator();
            if(ImGui::MenuItem(ui::tr("项目设置…"))){workspace.showSettings(EditorSettingsPage::Project);ImGui::SetWindowFocus(ui::tr("设置###settings"));}observe("menu.project-settings");
            if(ImGui::MenuItem(ui::tr("个人偏好…"))){workspace.showSettings(EditorSettingsPage::Preferences);ImGui::SetWindowFocus(ui::tr("设置###settings"));}observe("menu.preferences");
            ImGui::EndMenu();}observe("menu.Edit");
        if (studyChrome) {
            if (ImGui::BeginMenu(ui::tr("Preview"))) {
                item("Play", nullptr, EditorCommand::Play);
                item("Simulate", nullptr, EditorCommand::Simulate);
                if (enabled(s, EditorCommand::Resume)) item("Resume", nullptr, EditorCommand::Resume);
                else item("Pause", nullptr, EditorCommand::Pause);
                item("Step", nullptr, EditorCommand::Step);
                item("Stop", nullptr, EditorCommand::Stop);
                ImGui::Separator();
                if (ImGui::MenuItem(ui::tr("发布项目"))) publishPanel();
                observe("menu.Publish");
                ImGui::EndMenu();
            }
            observe("menu.Preview");
        }
        if(ImGui::BeginMenu(ui::tr("窗口"))){
            for(auto& panel:workspace.panels()) {
                if (!workspace.offered(panel.id)) continue;
                const auto title = panelLabel(s, panel);
                if (ImGui::MenuItem(ui::tr(title.c_str()), nullptr, panel.visible))
                    s.edit("workspace.panel", {{"id", panel.id}, {"visible", !panel.visible}});
                observe("panel."+panel.id);observe("tool."+panel.id);
            }
            ImGui::Separator();
            constexpr struct { const char* id; const char* label; } layouts[] = {
                {"authoring", "制作布局"}, {"debugging", "调试布局"}, {"workbench", "渲染管线工作台"}};
            for (const auto& [preset, label] : layouts) {
                if (ImGui::MenuItem(ui::tr(label), nullptr, workspace.presetId() == preset))
                    s.edit("workspace.preset", {{"id", preset}});
                observe(std::string("layout.") + preset);
            }
            item("Reset Layout",nullptr,EditorCommand::ResetLayout);ImGui::EndMenu();
        }observe("menu.View");
        if(ImGui::BeginMenu(ui::tr("物体"), !s.playing() && !s.building())) {
            const auto parent=s.context().selectedNode()?s.context().selectedNode()->id:std::string();
            ui::objectCreationMenu(s.nodePresets().describe(),[&](const auto& preset){s.edit("node.create-preset",{{"preset",preset},{"parent",parent}});},observe);
            ImGui::EndMenu();
        }observe("menu.GameObject");
        ui::disabledHint(s.playing() || s.building(), ui::tr("请先停止预览或等待发布结束。"));
        if (ImGui::BeginMenu(ui::tr("帮助"))) {
            for (const auto& entry : helpItems) {
                if (!entry.filename) ImGui::Separator();
                if (ImGui::MenuItem(ui::tr(entry.label))) help = &entry;
                observe(entry.id);
            }
            ImGui::EndMenu();
        }
        observe("menu.Help");
        ImGui::EndMenuBar();
    }
    // The menu closes on selection. Keep dialogs scoped to its persistent host window.
    if (help) {
        if (!help->filename) requestedPopup = ui::tr(help->label);
        else if (openTutorial(s, help->filename)) observe("help.opened");
        else requestedPopup = ui::tr("无法打开本地教程");
    }
    if (requestedPopup) ImGui::OpenPopup(requestedPopup);
    shortcutOverview(s, workspace, dpi, observe);
    if (ImGui::BeginPopupModal(ui::tr("无法打开本地教程"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(400.F * dpi);
        ImGui::TextUnformatted(ui::tr("请在日志中查看教程路径，检查安装文件和 Markdown 默认应用。"));
        ImGui::PopTextWrapPos();
        if (ui::button(ui::tr("关闭")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        observe("help.error.close");
        ImGui::EndPopup();
    }
    ImGui::End();
    ImGui::SetNextWindowPos({vp->Pos.x,vp->Pos.y+layout.menu});ImGui::SetNextWindowSize({vp->Size.x,layout.toolbar});
    ImGui::Begin(ui::tr("Toolbar###editor-toolbar"),nullptr,barFlags);
    auto button=[&](const char* title,const char* id,EditorCommand command,bool selected=false){
        const auto* reason = disabledReason(s, command);
        const auto* hint = command == EditorCommand::Save && !s.context().dirty()
            ? ui::tr("场景已保存，没有未保存的修改。") : title;
        ui::ButtonOptions options{ui::ButtonVariant::Toolbar, selected, reason != nullptr, reason ? reason : hint};
        if (ui::button(title, options)) execute(command);
        observe(id);
        ImGui::SameLine();
    };
    const bool studyToolbar = studyChrome && !s.playing();
    button(ui::tr(s.context().dirty() ? "保存" : "已保存"),"save",EditorCommand::Save,studyToolbar && s.context().dirty());
    const auto gap=ImGui::GetStyle().ItemSpacing.x;
    if (studyToolbar) {
        const char* focus = ui::tr("Study Focus");
        const char* workbench = ui::tr("Render Pipeline Workbench");
        const char* reset = ui::tr("重置布局");
        const auto width = ImGui::GetWindowWidth();
        const auto right = ImGui::GetStyle().WindowPadding.x + ui::buttonWidth(reset);
        const auto group = ui::buttonWidth(focus) + gap + ui::buttonWidth(workbench);
        const auto start = ui::toolbarGroupStart(width, ImGui::GetCursorPosX(), group, right + gap);
        const bool focused = workspace.presetId() == "custom" &&
            std::all_of(workspace.panels().begin(), workspace.panels().end(), [&](const auto& panel) {
                return panel.visible == (panel.id == "viewport" || workspace.projectDetail(panel.id));
            });
        const bool pipeline = workspace.presetId() == "workbench" && workspace.visible("render-graph");
        ImGui::SameLine(start);
        if (ui::button(focus, {ui::ButtonVariant::Toolbar, focused}))
            static_cast<void>(s.execute(EditorCommand::ResetLayout));
        observe("toolbar.study-focus");
        ImGui::SameLine();
        if (ui::button(workbench, {ui::ButtonVariant::Toolbar, pipeline}))
            s.edit("workspace.preset", {{"id", "workbench"}});
        observe("toolbar.workbench");
        ImGui::SameLine(std::max(start + group + gap, width - right));
        if (ui::button(reset, {ui::ButtonVariant::Toolbar})) resetLayout(s);
        observe("toolbar.reset-layout");
        ImGui::End();
        return;
    }
    const bool paused=s.runtime()&&s.runtime()->state()==RuntimeLifecycle::State::Paused;
    const auto runWidth=ui::buttonWidth(ui::tr("运行"))+ui::buttonWidth(paused?ui::tr("继续"):ui::tr("暂停"))+ui::buttonWidth(ui::tr("停止"))+3*gap;
    const auto fullWidth=runWidth+ui::buttonWidth(ui::tr("模拟"))+ui::buttonWidth(ui::tr("单步"))+2*gap;
    const auto rightWidth=ui::buttonWidth(ui::tr("发布项目"))+ui::buttonWidth(ui::tr("更多"))+3*gap;
    const bool full=ImGui::GetContentRegionAvail().x>=fullWidth+rightWidth;
    const auto groupWidth=full?fullWidth:runWidth;
    const auto position=ui::toolbarGroupStart(ImGui::GetWindowWidth(),ImGui::GetCursorPosX(),groupWidth,rightWidth);
    ImGui::SameLine(position);
    button(ui::tr("运行"),"play",EditorCommand::Play);
    if(full)button(ui::tr("模拟"),"simulate",EditorCommand::Simulate);
    button(paused?ui::tr("继续"):ui::tr("暂停"),paused?"resume":"pause",paused?EditorCommand::Resume:EditorCommand::Pause);
    if(full)button(ui::tr("单步"),"step",EditorCommand::Step);
    button(ui::tr("停止"),"stop",EditorCommand::Stop);
    if (ui::button(ui::tr("发布项目"))) publishPanel();
    observe("build");
    if(!full){ui::nextToolbarItem(ui::buttonWidth(ui::tr("更多")));if(ui::button(ui::tr("更多")))ImGui::OpenPopup("toolbar-more");observe("toolbar.more");
        if(ImGui::BeginPopup("toolbar-more")){
            if(ImGui::MenuItem(ui::tr("模拟"),nullptr,false,enabled(s,EditorCommand::Simulate)))execute(EditorCommand::Simulate);
            ui::disabledHint(!enabled(s,EditorCommand::Simulate),disabledReason(s,EditorCommand::Simulate));observe("simulate");
            if(ImGui::MenuItem(ui::tr("单步"),nullptr,false,enabled(s,EditorCommand::Step)))execute(EditorCommand::Step);
            ui::disabledHint(!enabled(s,EditorCommand::Step),disabledReason(s,EditorCommand::Step));observe("step");
            ImGui::EndPopup();
        }
    }
    ImGui::End();
}
void EditorChrome::status(EditorSession& s,float dpi,const Observer& observe,const Observer& openTask,EditorNotifications* notifications) {
    const auto* vp=ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({vp->Pos.x,vp->Pos.y+vp->Size.y-24*dpi});ImGui::SetNextWindowSize({vp->Size.x,24*dpi});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{8*dpi,2*dpi});
    ImGui::Begin(ui::tr("Status###editor-status"),nullptr,barFlags);
    const auto& c=s.context();
    ImGui::Text("%s | %s%s",c.isProject()?c.project().name.c_str():ui::tr("场景"),c.scene().sceneId.c_str(),c.dirty()?ui::tr(" * 未保存"):"");
    if (s.building()) {
        ImGui::SameLine();
        const auto action = s.buildResult().action;
        ImGui::TextUnformatted(action == GameBuildAction::Publish ? ui::tr("正在发布项目…") :
            action == GameBuildAction::Play && s.buildStatus().stage == "playing" ?
            ui::tr("正在试玩发行包…") : ui::tr("正在复核发行包…"));
    }
    const auto tasks=s.tasks().report();
    if (notifications) notifications->tasks(tasks);
    if(!tasks.empty()){
        const auto active=std::find_if(tasks.begin(),tasks.end(),[](const auto& task){return task.at("state")=="running";});
        const auto& task=active==tasks.end()?tasks.back():*active;
        const auto state=task.at("state").get<std::string>();
        const auto id=task.at("id").get<std::string>();
        char progress[80];
        std::snprintf(progress,sizeof(progress),ui::tr("后台任务 %.0f%%"),task.at("progress").get<float>()*100);
        const auto* label=state=="completed"?ui::tr("任务完成"):state=="failed"?ui::tr("任务失败"):
            state=="cancelled"?ui::tr("任务已取消"):task.at("cancelling")==true?ui::tr("正在取消任务"):progress;
        ImGui::SameLine();
        if(ImGui::SmallButton(label))openTask(id);
        observe("status.task."+id);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",task.at("source").get<std::string>().c_str());
    }
    if(!s.lastError().empty()){ImGui::SameLine();ui::resultMessage(s.lastError(),true);}
    const char* help=ui::tr("操作提示");
    const float helpWidth=ImGui::CalcTextSize(help).x;
    const float contentRight=ImGui::GetItemRectMax().x-ImGui::GetWindowPos().x;
    if(contentRight+helpWidth+24*dpi<ImGui::GetWindowWidth()){
        ImGui::SameLine(ImGui::GetWindowWidth()-helpWidth-16*dpi);ImGui::TextDisabled("%s",help);
        if(ImGui::IsItemHovered())ImGui::SetTooltip(ui::tr("右键拖动：飞行视角\nWASD：移动，E/Q：升降\nShift：加速，右键加滚轮：飞行速度\nAlt 加左键：环绕，中键：平移，滚轮：缩放\n%s / %s / %s：移动 / 旋转 / 缩放\n%s：聚焦选择，Ctrl+S：保存，Ctrl+P：运行或停止"),
            s.settings().get("editor.shortcuts.move").get<std::string>().c_str(),
            s.settings().get("editor.shortcuts.rotate").get<std::string>().c_str(),
            s.settings().get("editor.shortcuts.scale").get<std::string>().c_str(),
            s.settings().get("editor.shortcuts.frame").get<std::string>().c_str());
    }
    ImGui::End();ImGui::PopStyleVar();
}
}
#else
namespace azurerender {
void EditorChrome::draw(EditorSession&,EditorWorkspace&,float,const Observer&,EditorNotifications*,const std::function<void()>&,const HelpItem*){}
void EditorChrome::status(EditorSession&,float,const Observer&,const Observer&,EditorNotifications*){}
}
#endif
