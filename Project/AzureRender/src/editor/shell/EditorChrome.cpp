#include "ui/localization/Localization.hpp"
#include "EditorChrome.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "editor/ui/ObjectCreationMenu.hpp"
#include "ui/AppChrome.hpp"
#include "ui/BrandMark.hpp"
#include <algorithm>
#include <cstdio>
#include <map>
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
namespace azurerender {
namespace {
constexpr ImGuiWindowFlags barFlags=ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize
    |ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoDocking|ImGuiWindowFlags_NoSavedSettings
    |ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse;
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
void EditorChrome::draw(EditorSession& s,EditorWorkspace& workspace,float dpi,const Observer& observe) {
    const auto* vp=ImGui::GetMainViewport();const auto layout=EditorWorkspace::layout(vp->Size.x,vp->Size.y,dpi,s.settings().get("editor.compact").get<bool>());
    const bool studyChrome = s.study().studyChrome();
    const auto resetLayout = [&] {
        if (studyChrome && workspace.presetId() != "custom")
            s.edit("workspace.preset", {{"id", workspace.presetId()}});
        else static_cast<void>(s.execute(EditorCommand::ResetLayout));
    };
    const auto publishPanel = [&] {
        if (!workspace.visible("build")) s.edit("workspace.panel", {{"id", "build"}, {"visible", true}});
        ImGui::SetWindowFocus(ui::tr("发布项目###build"));
    };
    ImGui::SetNextWindowPos(vp->Pos);ImGui::SetNextWindowSize({vp->Size.x,layout.menu});
    ImGui::Begin(ui::tr("Menu###editor-menu"),nullptr,barFlags|ImGuiWindowFlags_MenuBar);
    if(ImGui::BeginMenuBar()) {
        ui::brandMark(ImGui::GetFontSize());ImGui::SameLine();ImGui::TextUnformatted("AzureRender");
        auto item=[&](const char* label,const char* shortcut,EditorCommand command){
            const std::map<std::string,const char*> names={{"Save",ui::tr("保存")},{"Reload",ui::tr("重新加载场景")},{"Undo",ui::tr("撤销")},{"Redo",ui::tr("重做")},{"Reload Assets",ui::tr("重新加载资源")},{"Reset Layout",ui::tr("重置布局")}};
            const auto name=names.find(label);
            if (ImGui::MenuItem(name == names.end() ? ui::tr(label) : name->second, shortcut, false, enabled(s, command))) {
                if (command == EditorCommand::ResetLayout) resetLayout();
                else static_cast<void>(s.execute(command));
            }
            observe(std::string("menu.")+label);
        };
        if(ImGui::BeginMenu(ui::tr("文件"))){if(ImGui::MenuItem(ui::tr("项目中心…")))workspace.setVisible("projects",true);observe("menu.Projects");item("Save","Ctrl+S",EditorCommand::Save);item("Reload",nullptr,EditorCommand::Reload);ImGui::EndMenu();}observe("menu.File");
        if(ImGui::BeginMenu(ui::tr("编辑"))){item("Undo","Ctrl+Z",EditorCommand::Undo);item("Redo","Ctrl+Y",EditorCommand::Redo);item("Reload Assets",nullptr,EditorCommand::ReloadAssets);
            ImGui::Separator();
            if(ImGui::MenuItem(ui::tr("项目设置…"))){workspace.settingsCategory=1;workspace.setVisible("settings",true);ImGui::SetWindowFocus(ui::tr("设置###settings"));}observe("menu.project-settings");
            if(ImGui::MenuItem(ui::tr("个人偏好…"))){workspace.settingsCategory=0;workspace.setVisible("settings",true);ImGui::SetWindowFocus(ui::tr("设置###settings"));}observe("menu.preferences");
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
                std::string title=panel.title.substr(0,panel.title.find("###"));
                if (ImGui::MenuItem(ui::tr(title.c_str()), nullptr, panel.visible))
                    s.edit("workspace.panel", {{"id", panel.id}, {"visible", !panel.visible}});
                observe("panel."+panel.id);observe("tool."+panel.id);
            }
            ImGui::Separator();
            for (const auto* preset : {"authoring", "debugging", "workbench"}) {
                const auto label = ui::tr(std::string_view(preset) == "workbench" ? "Render Pipeline Workbench" : preset);
                if (ImGui::MenuItem(label, nullptr, workspace.presetId() == preset))
                    s.edit("workspace.preset", {{"id", preset}});
                observe(std::string("layout.") + preset);
            }
            item("Reset Layout",nullptr,EditorCommand::ResetLayout);ImGui::EndMenu();
        }observe("menu.View");
        if(ImGui::BeginMenu(ui::tr("物体"))) {
            ImGui::BeginDisabled(s.playing()||s.building());
            const auto parent=s.context().selectedNode()?s.context().selectedNode()->id:std::string();
            ui::objectCreationMenu(s.nodePresets().describe(),[&](const auto& preset){s.edit("node.create-preset",{{"preset",preset},{"parent",parent}});},observe);
            ImGui::EndDisabled();ImGui::EndMenu();
        }observe("menu.GameObject");
        if(ImGui::BeginMenu(ui::tr("帮助"))){ImGui::TextUnformatted(ui::tr("Editor tutorial: docs/tutorials/editor-first-game.md"));ImGui::TextUnformatted(ui::tr("W/E/R: transform | F: frame selection | Ctrl+S: save"));ImGui::EndMenu();}observe("menu.Help");
        ImGui::EndMenuBar();
    }ImGui::End();
    ImGui::SetNextWindowPos({vp->Pos.x,vp->Pos.y+layout.menu});ImGui::SetNextWindowSize({vp->Size.x,layout.toolbar});
    ImGui::Begin(ui::tr("Toolbar###editor-toolbar"),nullptr,barFlags);
    auto button=[&](const char* title,const char* id,EditorCommand command,bool selected=false){
        ui::ButtonOptions options;options.variant=ui::ButtonVariant::Toolbar;options.disabled=!enabled(s,command);options.tooltip=options.disabled?ui::tr("当前运行或构建状态下不可用"):title;
        options.selected = selected;
        if(ui::button(title,options))static_cast<void>(s.execute(command));observe(id);
        if(!enabled(s,command)&&ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip(ui::tr("当前运行或构建状态下不可用"));
        ImGui::SameLine();
    };
    const bool studyToolbar = studyChrome && !s.playing();
    button(ui::tr("保存"),"save",EditorCommand::Save,studyToolbar && s.context().dirty());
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
        if (ui::button(reset, {ui::ButtonVariant::Toolbar})) resetLayout();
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
            if(ImGui::MenuItem(ui::tr("模拟"),nullptr,false,enabled(s,EditorCommand::Simulate)))static_cast<void>(s.execute(EditorCommand::Simulate));observe("simulate");
            if(ImGui::MenuItem(ui::tr("单步"),nullptr,false,enabled(s,EditorCommand::Step)))static_cast<void>(s.execute(EditorCommand::Step));observe("step");
            ImGui::EndPopup();
        }
    }
    ImGui::End();
}
void EditorChrome::status(EditorSession& s,float dpi,const Observer& observe,const Observer& openTask) {
    const auto* vp=ImGui::GetMainViewport();
    ImGui::SetNextWindowPos({vp->Pos.x,vp->Pos.y+vp->Size.y-24*dpi});ImGui::SetNextWindowSize({vp->Size.x,24*dpi});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{8*dpi,2*dpi});
    ImGui::Begin(ui::tr("Status###editor-status"),nullptr,barFlags);
    const auto& c=s.context();
    ImGui::Text("%s | %s%s",c.isProject()?c.project().name.c_str():"Scene",c.scene().sceneId.c_str(),c.dirty()?ui::tr(" * 未保存"):"");
    if (s.building()) {
        ImGui::SameLine();
        const auto action = s.buildResult().action;
        ImGui::TextUnformatted(action == GameBuildAction::Publish ? ui::tr("正在发布项目…") :
            action == GameBuildAction::Play && s.buildStatus().stage == "playing" ?
            ui::tr("正在试玩发行包…") : ui::tr("正在复核发行包…"));
    }
    const auto tasks=s.tasks().report();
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
        if(ImGui::IsItemHovered())ImGui::SetTooltip(ui::tr("右键拖动：飞行视角\nWASD：移动，E/Q：升降\nShift：加速，右键加滚轮：飞行速度\nAlt 加左键：环绕，中键：平移，滚轮：缩放\n%s / %s / %s：移动 / 旋转 / 缩放\nF：聚焦选择，Ctrl+S：保存，Ctrl+P：运行或停止"),
            s.settings().get("editor.shortcuts.move").get<std::string>().c_str(),
            s.settings().get("editor.shortcuts.rotate").get<std::string>().c_str(),
            s.settings().get("editor.shortcuts.scale").get<std::string>().c_str());
    }
    ImGui::End();ImGui::PopStyleVar();
}
}
#else
namespace azurerender {
void EditorChrome::draw(EditorSession&,EditorWorkspace&,float,const Observer&){}
void EditorChrome::status(EditorSession&,float,const Observer&,const Observer&){}
}
#endif
