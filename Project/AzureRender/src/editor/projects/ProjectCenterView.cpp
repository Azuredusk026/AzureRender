#include "ProjectCenterView.hpp"
#include "RecentProjectWidgets.hpp"
#include "ProjectTemplatePicker.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "editor/EditorWorkspace.hpp"
#include "platform/PathSelection.hpp"
#include "ui/BrandMark.hpp"
#include "ui/FileName.hpp"
#include "ui/PathField.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"
#include <imgui.h>
#include <GLFW/glfw3.h>
#include <algorithm>

namespace azurerender {
void ProjectCenterView::draw(ProjectCenterController& controller, const std::function<void(const std::string&)>& observe) {
    namespace fs = std::filesystem;
    const auto watch = [&](const std::string& id) { if (observe) observe(id); };
    const auto* viewport = ImGui::GetMainViewport();
    if (!titleSet_ && viewport->PlatformHandle) {
        glfwSetWindowTitle(static_cast<GLFWwindow*>(viewport->PlatformHandle), "Azure Studio");
        titleSet_ = true;
    }
    const auto clear = [&] { controller.dismissFeedback(); diagnostic_.clear(); };
    const auto choose = [&](const char* title, bool directory = false) {
        PathSelectionRequest request;
        request.title = title;
        request.directory = directory;
        if (!directory) request.extensions = {".azureproject"};
        request.owner = viewport->PlatformHandleRaw;
        const auto result = choosePath(request);
        if (!result.cancelled) clear();
        if (!result.diagnostic.empty()) {
            RuntimeDiagnostics::instance().warning("editor.project.dialog", result.diagnostic);
            diagnostic_ = "无法选择路径，请检查该位置后重试。";
        }
        return result.path;
    };
    const auto reveal = [&](const fs::path& path) {
        clear();
        try { revealPath(path); }
        catch (const std::exception& error) {
            RuntimeDiagnostics::instance().warning("editor.project.reveal", error.what());
            diagnostic_ = "无法打开目录。请检查位置和访问权限。";
        }
    };

    const auto scale = ImGui::GetStyle().FontScaleDpi;
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::Begin(ui::tr("Azure Studio###project-center"), nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    const auto width = std::min(880 * scale, ImGui::GetContentRegionAvail().x);
    ImGui::SetCursorPosX(std::max(ImGui::GetStyle().WindowPadding.x, (viewport->WorkSize.x - width) / 2));
    ImGui::BeginChild("Center content", {width, 0}, ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::Dummy({0, 12 * scale});
    ImGui::PushFont(nullptr, 24);
    ui::brandMark(36 * scale);
    ImGui::SameLine();
    ImGui::TextUnformatted("Azure Studio");
    ImGui::PopFont();
    ImGui::Spacing();
    ImGui::BeginDisabled(controller.busy());
    const char* routes[] = {ui::tr("最近项目"), ui::tr("打开项目"), ui::tr("新建项目")};
    const char* ids[] = {"center.recent.tab", "center.open.tab", "center.new.tab"};
    for (int i = 0; i < 3; ++i) {
        if (i) ui::nextToolbarItem(ui::buttonWidth(routes[i]));
        if (ui::button(routes[i], {ui::ButtonVariant::Default, route_ == i})) {
            clear();
            route_ = i;
            if (i == 0) controller.refreshRecent();
        }
        watch(ids[i]);
    }
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    if (controller.busy())
        ui::taskFeedback(ui::tr(controller.operation().c_str()), ui::tr("任务完成后进入编辑器。关闭窗口会等待当前项目事务结束。"));
    const auto& issue = diagnostic_.empty() ? controller.diagnostic() : diagnostic_;
    if (!issue.empty()) {
        ui::resultMessage(ui::tr(issue.c_str()), true);
        watch("center.error");
    } else if (!controller.notice().empty()) {
        ui::statusText(ui::tr(controller.notice().c_str()), ui::StatusKind::Success);
        watch("center.notice");
    }

    ImGui::BeginDisabled(controller.busy());
    if (route_ == 0) {
        const auto* clean = ui::tr("清除所有失效记录");
        const auto* refresh = ui::tr("刷新");
        const float tools = ui::buttonWidth(clean) + ui::buttonWidth(refresh) + 2 * ImGui::GetStyle().ItemSpacing.x;
        const float available = ImGui::GetContentRegionAvail().x;
        ui::searchField("##search", ui::tr("搜索项目"), search_,
                        available > tools + 150 * scale ? available - tools - 2 : -1.F);
        watch("center.search");
        ui::nextToolbarItem(ui::buttonWidth(refresh));
        if (ui::button(refresh)) { clear(); controller.refreshRecent(true); }
        watch("center.refresh");
        if (clearUnavailableButton(controller.recent())) {
            diagnostic_.clear();
            controller.clearUnavailable();
        }
        watch("center.clear-unavailable");
        std::string forgetPath;
        bool matched = false;
        for (const auto& project : controller.recent()) {
            const auto& path = project.at("path").get_ref<const std::string&>();
            const auto& name = project.at("name").get_ref<const std::string&>();
            const auto& id = project.at("id").get_ref<const std::string&>();
            if (search_.IsActive() && !search_.PassFilter((name + " " + path).c_str())) continue;
            matched = true;
            ImGui::PushID(path.c_str());
            ui::card("Project", [&] {
                ui::sectionHeading(name.c_str());
                recentProjectPath(path);
                const bool valid = project.at("available");
                if (!valid) ui::resultMessage(ui::tr(project.at("diagnostic").get_ref<const std::string&>().c_str()), true);
                if (ui::button(ui::tr("打开"), {ui::ButtonVariant::Primary, false, !valid})) {
                    diagnostic_.clear();
                    controller.open(fs::u8path(path));
                }
                watch("center.recent." + id);
                ui::nextToolbarItem(ui::buttonWidth(ui::tr("重新定位")));
                if (ui::button(ui::tr("重新定位"))) {
                    const auto selected = choose(ui::tr("定位项目文档"));
                    if (!selected.empty()) controller.open(selected);
                }
                watch("center.locate." + id);
                ui::nextToolbarItem(ui::buttonWidth(ui::tr("移除记录")));
                if (ui::button(ui::tr("移除记录"))) forgetPath = path;
                watch("center.forget." + id);
            });
            ImGui::PopID();
        }
        if (!forgetPath.empty()) { diagnostic_.clear(); controller.forget(forgetPath); }
        if (!matched) {
            if (controller.recent().empty())
                ui::emptyState(ui::tr("开始制作第一个项目"), ui::tr("选择“新建项目”创建可编辑工程，或选择“打开项目”浏览项目文档。"));
            else ui::emptyState(ui::tr("没有匹配的项目"), ui::tr("请尝试其他项目名称或路径。"));
        }
    } else if (route_ == 1) {
        ui::card("Open", [&] {
            if (ui::pathField(ui::tr("项目文档"), projectPath_, "center.open", watch)) {
                const auto selected = choose(ui::tr("打开项目"));
                if (!selected.empty()) projectPath_ = selected.u8string();
            }
            if (ui::button(ui::tr("打开项目"), {ui::ButtonVariant::Primary, false, projectPath_.empty()})) {
                diagnostic_.clear();
                controller.open(fs::u8path(projectPath_));
            }
            watch("center.open");
            if (!projectPath_.empty()) {
                ui::nextToolbarItem(ui::buttonWidth(ui::tr("打开所在文件夹")));
                if (ui::button(ui::tr("打开所在文件夹"))) reveal(fs::u8path(projectPath_));
                watch("center.reveal");
            }
        });
    } else {
        ui::card("New", [&] {
            const auto* selected = drawProjectTemplatePicker(template_, "center.template", watch);
            ImGui::Spacing();
            ImGui::TextUnformatted(ui::tr("项目名称"));
            ImGui::SetNextItemWidth(-1);
            if (ui::inputText("##name", name_)) clear();
            watch("center.name");
            if (ui::pathField(ui::tr("父目录"), parent_, "center.parent", watch, "center.parent")) {
                const auto parent = choose(ui::tr("选择项目父目录"), true);
                if (!parent.empty()) parent_ = parent.u8string();
            }
            const bool valid = ui::safeFileName(name_);
            if (!valid) ui::statusText(ui::tr("项目名称应为合法目录名"), ui::StatusKind::Warning);
            else if (!parent_.empty())
                ImGui::TextWrapped(ui::tr("工程目录：%s"), (fs::u8path(parent_) / fs::u8path(name_)).u8string().c_str());
            const bool disabled = !selected || !valid || parent_.empty();
            if (ui::button(ui::tr("创建项目"), {ui::ButtonVariant::Primary, false, disabled}) && selected) {
                diagnostic_.clear();
                controller.create(selected->id, fs::u8path(parent_) / fs::u8path(name_), name_);
            }
            ui::disabledHint(selected && disabled, ui::tr("请填写有效的项目名称并选择父目录。"));
            watch("center.create");
        });
    }
    ImGui::EndDisabled();
    ImGui::Separator();
    if (ui::button(ui::tr("查看启动日志"))) reveal(EditorWorkspace::configDirectory() / "logs");
    watch("center.logs");
    ImGui::EndChild();
    ImGui::End();
}
} // namespace azurerender
