#include "ui/localization/Localization.hpp"
#include "ProjectCenterView.hpp"
#include "ProjectTemplatePicker.hpp"
#include "ui/Widgets.hpp"
#include "ui/FileName.hpp"
#include "ui/PathField.hpp"
#include "ui/Icons.hpp"
#include "ui/BrandMark.hpp"
#include "platform/PathSelection.hpp"
#include "editor/EditorWorkspace.hpp"
#include <imgui.h>
#include <GLFW/glfw3.h>
#include <algorithm>
namespace azurerender {
void ProjectCenterView::draw(ProjectCenterController& controller,const std::function<void(const std::string&)>& observe) {
    const auto watch=[&](const std::string& id){if(observe)observe(id);};
    const auto* viewport=ImGui::GetMainViewport();
    if (!titleSet_ && viewport->PlatformHandle) {
        glfwSetWindowTitle(static_cast<GLFWwindow*>(viewport->PlatformHandle), "Azure Studio");
        titleSet_ = true;
    }
    const auto scale=ImGui::GetStyle().FontScaleDpi;
    const auto tokens=ui::ThemeTokens::dark();
    ImGui::SetNextWindowPos(viewport->WorkPos);ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin(ui::tr("Azure Studio###project-center"),nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
    const auto width=std::min(920*scale,ImGui::GetContentRegionAvail().x);
    ImGui::SetCursorPosX(std::max(ImGui::GetStyle().WindowPadding.x,(viewport->WorkSize.x-width)/2));
    ImGui::BeginChild("Center content",{width,0},ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::Spacing();ImGui::PushFont(nullptr,24);ui::brandMark(40*scale);ImGui::SameLine();ImGui::TextColored(tokens.accent,"Azure Studio");ImGui::PopFont();
    ui::sectionHeading(ui::tr("项目中心"),ui::tr("创建独立项目，或打开已有项目继续制作。"));
    ImGui::Separator();
    if(controller.busy())ui::taskFeedback(ui::tr(controller.operation().c_str()),ui::tr("任务完成后进入编辑器。关闭窗口会等待当前项目事务结束。"));
    if(!controller.diagnostic().empty()||!diagnostic_.empty())ui::card("Diagnostics",[&]{ui::resultMessage(controller.diagnostic(),true);ui::resultMessage(diagnostic_,true);});
    ImGui::BeginDisabled(controller.busy());
    {
        const char* routes[]={ui::tr("最近项目"),ui::tr("打开项目"),ui::tr("新建项目")};
        const char* ids[]={"center.recent.tab","center.open.tab","center.new.tab"};
        for(int i=0;i<3;++i){if(i)ImGui::SameLine();ui::ButtonOptions option;option.selected=route_==i;
            option.variant=i==2?ui::ButtonVariant::Primary:ui::ButtonVariant::Default;
            if(ui::button(routes[i],option))route_=i;watch(ids[i]);}
        ImGui::Spacing();ImGui::Separator();ImGui::Spacing();
        const bool recent=route_==0;
        if(recent) {
            ui::inputText(ui::tr("搜索项目"),search_);ImGui::SameLine();
            if(ui::button(ui::tr("刷新")))controller.refreshRecent();
            const auto& projects=controller.recent();
            std::string forgetPath;
            if(projects.empty())ui::card("Welcome",[]{ui::sectionHeading(ui::tr("开始制作第一个项目"),ui::tr("选择“新建项目”创建可编辑工程，或选择“打开项目”浏览项目文档。"));});
            for(const auto& project:projects) {
                const auto path=project.at("path").get<std::string>();
                if(!search_.empty()&&path.find(search_)==std::string::npos&&project.at("name").get<std::string>().find(search_)==std::string::npos)continue;
                ImGui::PushID(path.c_str());
                ui::card("Project",[&]{
                    ui::sectionHeading(project.at("name").get_ref<const std::string&>().c_str());
                    ImGui::TextWrapped("%s",path.c_str());
                    const bool available=project.at("available");
                    ImGui::TextDisabled("%s",available?ui::tr("兼容 · 可打开"):ui::tr("需要重新定位或检查兼容版本"));
                    ui::ButtonOptions open;open.disabled=!available;open.variant=ui::ButtonVariant::Primary;
                    if(ui::button(ui::tr("打开"),open))controller.open(std::filesystem::u8path(path));watch("center.recent."+project.at("id").get<std::string>());
                    ImGui::SameLine();if(ui::button(ui::tr("重新定位"))) {
                        const auto r=choosePath({ui::tr("定位项目文档"),false,{}, {".azureproject"}});
                        if(!r.path.empty())controller.open(r.path);diagnostic_=r.diagnostic;
                    }watch("center.locate."+project.at("id").get<std::string>());
                    ImGui::SameLine();if(ui::button(ui::tr("移除记录")))forgetPath=path;
                    if(!available)ui::resultMessage(project.value("diagnostic",std::string(ui::tr("项目不可用"))),true);
                });ImGui::PopID();
            }
            if(!forgetPath.empty())controller.forget(forgetPath);
        }
        const bool openTab=route_==1;
        if(openTab) {
            ui::card("Open",[&]{
                ui::sectionHeading(ui::tr("打开项目"),ui::tr("选择 .azureproject 文档。项目目录可以位于任意盘符。"));
                if (ui::pathField(ui::tr("项目文档"), projectPath_, "center.open", watch)) {
                    const auto result = choosePath({ui::tr("打开项目"), false, {}, {".azureproject"}});
                    if (!result.path.empty()) projectPath_ = result.path.u8string();
                    diagnostic_ = result.diagnostic;
                }
                ui::ButtonOptions open;open.disabled=projectPath_.empty();open.variant=ui::ButtonVariant::Primary;
                if(ui::button(ui::tr("打开项目"),open))controller.open(std::filesystem::u8path(projectPath_));watch("center.open");
                if(!projectPath_.empty()&&ui::button(ui::tr("打开所在文件夹"))) {try{revealPath(std::filesystem::u8path(projectPath_));}catch(const std::exception& e){diagnostic_=e.what();}}
            });
        }
        const bool newTab=route_==2;
        if(newTab) {
            ui::card("New",[&]{
                ui::sectionHeading(ui::tr("新建项目"),ui::tr("项目资产、配置与可重建缓存保存在独立工程目录。"));
                ImGui::TextUnformatted(ui::tr("项目名称"));ImGui::SetNextItemWidth(-1);ui::inputText("##name",name_);watch("center.name");
                if (ui::pathField(ui::tr("父目录"), parent_, "center.parent", watch, "center.parent")) {
                    const auto result = choosePath({ui::tr("选择项目父目录"), true});
                    if (!result.path.empty()) parent_ = result.path.u8string();
                    diagnostic_ = result.diagnostic;
                }
                const auto& selected = drawProjectTemplatePicker(template_, "center.template", watch);
                const bool valid = ui::safeFileName(name_);
                if (!valid) ui::statusText(ui::tr("项目名称应为合法目录名"), ui::StatusKind::Warning);
                else if (!parent_.empty()) ImGui::TextWrapped(ui::tr("工程目录：%s"),
                    (std::filesystem::u8path(parent_)/std::filesystem::u8path(name_)).u8string().c_str());
                ui::ButtonOptions create;
                create.variant = ui::ButtonVariant::Primary;
                create.disabled = !valid || parent_.empty();
                if (ui::button(ui::tr("创建项目"), create))
                    controller.create(selected.id, std::filesystem::u8path(parent_)/std::filesystem::u8path(name_), name_);
                ui::disabledHint(create.disabled, ui::tr("请填写有效的项目名称并选择父目录。"));
                watch("center.create");
            });
        }

    }
    ImGui::EndDisabled();ImGui::Spacing();
    ImGui::TextDisabled("Azure Studio · Windows");ImGui::SameLine();
    if(ui::button(ui::tr("查看启动日志"))){try{revealPath(EditorWorkspace::configDirectory()/"logs");}catch(const std::exception& e){diagnostic_=e.what();}}
    ImGui::EndChild();ImGui::End();
}
}
