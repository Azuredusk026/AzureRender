#include "ui/localization/Localization.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "editor/projects/ProjectTemplatePicker.hpp"
#include "editor/projects/RecentProjectWidgets.hpp"
#include "editor/shell/EditorActions.hpp"
#include "ui/Widgets.hpp"
#include "ui/FileName.hpp"
#include "ui/UiScopes.hpp"
#ifdef AZURERENDER_HAS_IMGUI
namespace azurerender {
void ImGuiEditorLayer::drawProjectBrowserPanel(PanelContext&) {
    if(!ImGui::Begin(ui::tr("项目中心###projects"),workspace_.open("projects"))){ImGui::End();return;}
    ui::sectionHeading(ui::tr("Projects"),ui::tr("Create, open and resume independently stored projects."));
    {
    ui::ScopedDisabled locked(session_->playing() || session_->building() || session_->context().importing() || session_->dropImporting(),
                              ui::tr("请先停止预览或等待发布、导入结束。"));
    drawPathInput(ui::tr("Project document"),projectOpenPath_,"project.open",false,{".azureproject"});
    if(ui::button(ui::tr("Open project"),{ui::ButtonVariant::Primary,false,projectOpenPath_.empty(),projectOpenPath_.empty()?ui::tr("请先选择项目文档。"):""}))
        session_->edit("project.open",{{"path",projectOpenPath_}});
    observeWidget("project.open");
    ImGui::Separator();ui::sectionHeading(ui::tr("New project"));
    const auto* selected = drawProjectTemplatePicker(projectTemplate_, "project.template",
        [this](const std::string& id) { observeWidget(id); });
    if (actions_ && std::exchange(actions_->newProjectRequested, false)) {
        ImGui::SetKeyboardFocusHere();
        ImGui::SetScrollHereY(.25F);
    }
    ui::inputText(ui::tr("项目名称"),projectName_);observeWidget("project.name");
    drawPathInput(ui::tr("Parent directory"),projectDestination_,"project.create",true);
    ImGui::TextWrapped(ui::tr("The project is created in a new subdirectory named after the project."));
    const bool valid = selected && ui::safeFileName(projectName_) && !projectDestination_.empty();
    if (!ui::safeFileName(projectName_)) ui::statusText(ui::tr("项目名称应为合法目录名"), ui::StatusKind::Warning);
    ImGui::BeginDisabled(!valid);
    if(ui::button(ui::tr("Create project")) && selected)session_->edit("project.create",{{"templateId",selected->id},
        {"destination",(std::filesystem::u8path(projectDestination_)/std::filesystem::u8path(projectName_)).u8string()},{"name",projectName_}});
    ui::disabledHint(selected && !valid, ui::tr("请填写有效的项目名称并选择父目录。"));
    observeWidget("project.create");ImGui::EndDisabled();
    ImGui::Separator();ui::sectionHeading(ui::tr("Recent projects"));
    auto& projects = session_->projects();
    const auto currentPath = session_->context().isProject() ? session_->context().project().file : std::filesystem::path{};
    if (ImGui::IsWindowAppearing() || projectRecents_.is_null() || recentProject_ != currentPath) {
        projectRecents_ = projects.recent();
        recentProject_ = currentPath;
    }
    if (ui::button(ui::tr("刷新"))) {
        projectRecents_ = projects.recent();
        notifications_.toasts.post("recent-refreshed", ui::tr("已刷新最近项目。"));
    }
    observeWidget("project.refresh");
    if (clearUnavailableButton(projectRecents_)) {
        try {
            const auto count = projects.clearUnavailable();
            projectRecents_ = projects.recent();
            notifications_.toasts.post("recent-cleaned", ui::tr(count ? "已清除失效记录，项目文件保持不变。" : "最近项目均可用。"));
        } catch (const std::exception&) {
            notifications_.toasts.post("recent-error", ui::tr("无法更新最近项目。请检查配置目录的写入权限。"), ui::StatusKind::Error);
        }
    }
    observeWidget("project.clear-unavailable");
    if (projectRecents_.empty()) ImGui::TextDisabled("%s", ui::tr("暂无最近项目"));
    for(const auto& project:projectRecents_){
        const auto path=project.at("path").get<std::string>();ImGui::PushID(path.c_str());
        const bool available=project.at("available").get<bool>();
        ImGui::BeginDisabled(!available);
        if(ImGui::Selectable(project.at("name").get<std::string>().c_str()))session_->edit("project.open",{{"path",path}});
        ui::disabledHint(!available, ui::tr("请先重新定位项目文档。"));
        observeWidget("project.recent."+project.at("id").get<std::string>());ImGui::EndDisabled();
        recentProjectPath(path);
        if(!available){
            ui::resultMessage(ui::tr(project.at("diagnostic").get_ref<const std::string&>().c_str()), true);
            if(ui::button(ui::tr("Locate document"))) {
                const auto result=session_->edit("path.choose",{{"purpose","project.open"},{"title",ui::tr("Locate project document")},{"directory",false},{"extensions",{".azureproject"}}});
                if(result&&!result.value.value("cancelled",true)) {
                    projectOpenPath_=result.value.at("path").get<std::string>();
                    session_->edit("project.open",{{"path",projectOpenPath_}});
                }
            }
        }
        ImGui::PopID();
    }
    }
    ImGui::End();
}
}
#endif
