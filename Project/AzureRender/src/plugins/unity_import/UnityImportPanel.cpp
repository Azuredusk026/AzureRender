#include "UnityWizard.hpp"
#include "editor/EditorSession.hpp"
#include "platform/PathSelection.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>

namespace azurerender::unity_import {
namespace {
using Step = Wizard::Step;
using Style = ui::ButtonVariant;
using Observe = std::function<void(const std::string&)>;

class Panel final : public IEditorPanel {
public:
    Panel(EditorSession& session, Wizard& wizard) : session_(session), wizard_(wizard) {}
    std::string_view id() const noexcept override { return "unity-import"; }
    std::string_view title() const noexcept override { return "Unity Import"; }

    void draw(PanelContext& context) override {
        const float dpi = context.ui().dpi;
        ImGui::SetNextWindowSize({880*dpi, 460*dpi}, ImGuiCond_FirstUseEver);
        ui::WindowScope window("Unity Import###unity-import", session_.workspace().open("unity-import"));
        if (!window) return;
        auto& w = wizard_;
        const auto& observe = context.ui().observe;
        const char* labels[] = {"01  Unity 工程", "02  资产预览", "03  导入选项", "04  后台任务", "05  完成"};
        const auto theme = ui::ThemeTokens::dark();
        for (int i = 0; i < 5; ++i) {
            if (i && ImGui::GetContentRegionAvail().x > 0 && ImGui::GetWindowWidth() > 650*dpi)
                ImGui::SameLine(0, 26*dpi);
            if (ImGui::GetWindowWidth() <= 650*dpi && int(w.step) != i) continue;
            ImGui::TextColored(int(w.step) == i ? theme.accent : theme.muted, "%s", labels[i]);
        }
        ImGui::Separator();
        switch (w.step) {
        case Step::Source:
            ImGui::TextWrapped("选择包含 Assets 的 Unity 工程，或输入完整路径。扫描只读取来源。");
            if (pathRow("工程目录", "unity.source", w.source, observe, dpi, true))
                edit("unity.scan", {{"source",w.source}});
            if (ui::button("扫描工程", {Style::Primary, false, w.source.empty() || w.busy()}))
                edit("unity.scan", {{"source",w.source}});
            observe("unity.scan");
            break;
        case Step::Preview: preview(observe, dpi); break;
        case Step::Options: options(observe, dpi); break;
        case Step::Running:
            if (ui::button("取消任务", {Style::Danger})) edit("unity.cancel");
            observe("unity.cancel");
            ImGui::SameLine();
            ImGui::ProgressBar(w.progress(), {-1, ImGui::GetFrameHeight()});
            break;
        case Step::Result:
            if (ui::button("打开生成的工程", {Style::Primary})) edit("project.open", {{"path",w.project}});
            observe("unity.open");
            ImGui::SameLine();
            if (ui::button("继续导入")) { w.step = Step::Preview; w.target.clear(); w.error.clear(); }
            observe("unity.again");
            ImGui::TextWrapped("%s", w.project.c_str());
            break;
        }
        if (!w.error.empty()) ui::resultMessage(w.error, true);
        if (w.step == Step::Running || w.step == Step::Result || !w.error.empty()) {
            ui::ChildScope log("##events", {0,0}, ImGuiChildFlags_Borders);
            if (log) {
                const bool bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY()-1;
                for (const auto& line : w.log()) ImGui::TextWrapped("%s", line.c_str());
                if (bottom) ImGui::SetScrollHereY(1);
            }
        }
    }

private:
    void edit(const char* command, Json args = Json::object()) {
        const auto result = session_.edit(command, std::move(args));
        if (!result) wizard_.error = result.diagnostics.empty() ? "操作失败" :
            result.diagnostics.front().value("message", "操作失败");
    }

    bool pathRow(const char* label, const char* key, std::string& text, const Observe& observe,
                 float dpi, bool directory) {
        ImGui::PushID(key);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        ImGui::SameLine(108*dpi);
        ImGui::SetNextItemWidth(std::max(80*dpi, ImGui::GetContentRegionAvail().x-86*dpi));
        ui::inputText("##path", text);
        observe(key);
        ImGui::SameLine();
        const bool browse = ui::button("浏览…");
        observe(std::string(key) + ".browse");
        ImGui::PopID();
        if (!browse) return false;
        PathSelectionRequest request;
        request.title = label;
        request.directory = directory;
        if (!directory) request.extensions = {".json"};
        auto result = choosePath(request);
        if (result.cancelled) return false;
        if (!result.diagnostic.empty()) { wizard_.error = result.diagnostic; return false; }
        if (directory && &text == &wizard_.target)
            result.path /= std::filesystem::u8path(wizard_.scene).stem();
        text = result.path.u8string();
        return true;
    }

    void preview(const Observe& observe, float dpi) {
        auto& w = wizard_;
        const auto& groups = w.inventory.at("groups");
        if (ui::button("更换工程")) { w.step = Step::Source; w.error.clear(); }
        observe("unity.back");
        ImGui::SameLine();
        if (ui::button("下一步", {Style::Primary,false,w.scene.empty()})) w.step = Step::Options;
        observe("unity.next");
        ImGui::SameLine();
        ImGui::TextWrapped("%s", w.scene.empty() ? "未发现可用的文本场景或预制体" : w.scene.c_str());
        const char* names[] = {"场景与预制体", "材质", "动画", "UI"};
        const char* keys[] = {"scenes", "materials", "animations", "ui"};
        for (int i = 0; i < 4; ++i) {
            if (i && ImGui::GetWindowWidth() > 460*dpi) ImGui::SameLine();
            const auto label = std::string(names[i]) + "  " + std::to_string(groups.at(keys[i]).size());
            if (ui::button(label.c_str(), {Style::Toolbar, i == group_})) group_ = i;
            observe(std::string("unity.") + keys[i]);
        }
        if (w.inventory.at("skipped") != 0) {
            ImGui::TextColored(ui::ThemeTokens::dark().warning, "已跳过 %d 项", w.inventory.at("skipped").get<int>());
            if (ImGui::CollapsingHeader("扫描诊断"))
                for (const auto& line : w.log()) ImGui::TextWrapped("%s", line.c_str());
        }
        const auto& rows = groups.at(keys[group_]);
        ui::ChildScope child(keys[group_], {0,0}, ImGuiChildFlags_Borders);
        if (!child) return;
        if (rows.empty()) ImGui::TextDisabled("未发现此类资产");
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()));
        while (clipper.Step()) for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const auto& row = rows.at(i);
            const auto& path = row.at("path").get_ref<const std::string&>();
            ImGui::PushID(i);
            if (group_ == 0) {
                if (ImGui::Selectable(path.c_str(), w.scene == path)) w.scene = path;
                observe("unity.scene." + std::to_string(i));
            } else {
                ImGui::TextColored(ui::ThemeTokens::dark().accent, "%s", row.at("detail").get_ref<const std::string&>().c_str());
                ImGui::SameLine();
                ImGui::TextUnformatted(path.c_str());
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", path.c_str());
            ImGui::PopID();
        }
    }

    void options(const Observe& observe, float dpi) {
        auto& w = wizard_;
        if (ui::button("返回清单")) { w.step = Step::Preview; w.error.clear(); }
        observe("unity.preview");
        ImGui::SameLine();
        if (ui::button("开始导入", {Style::Primary,false,w.target.empty()}))
            edit("unity.import", {{"scene",w.scene},{"target",w.target},{"strict",w.strict},
                {"workers",w.workers},{"preserve",w.preserve},{"profiles",w.profiles},{"runtime",w.runtime}});
        observe("unity.import");
        ImGui::SameLine();
        ImGui::TextWrapped("%s", w.scene.c_str());
        pathRow("新工程路径", "unity.target", w.target, observe, dpi, true);
        ImGui::TextDisabled("浏览时选择父目录。导入会新建工程目录，仅编译所选入口及其依赖。");
        ImGui::Checkbox("严格模式", &w.strict);
        observe("unity.strict");
        ImGui::SameLine();
        ImGui::Checkbox("保留自定义材质属性", &w.preserve);
        observe("unity.preserve");
        if (ImGui::GetWindowWidth() > 620*dpi) ImGui::SameLine();
        ImGui::SetNextItemWidth(115*dpi);
        ImGui::SliderInt("片段工作进程", &w.workers, 1, 6);
        if (ImGui::CollapsingHeader("可选清单")) {
            pathRow("材质画像", "unity.profiles", w.profiles, observe, dpi, false);
            pathRow("运行期配置", "unity.runtime", w.runtime, observe, dpi, false);
        }
    }

    EditorSession& session_;
    Wizard& wizard_;
    int group_ = 0;
};
}

std::unique_ptr<IEditorPanel> makePanel(EditorSession& session, Wizard& wizard) {
    return std::make_unique<Panel>(session, wizard);
}
}
