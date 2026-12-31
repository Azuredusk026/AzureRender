#include "editor/ImGuiEditorLayer.hpp"
#include "ui/AdvancedInfo.hpp"
#include "ui/UiMetrics.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>

namespace azurerender {

void ImGuiEditorLayer::drawProblemsPanel(PanelContext&) {
    if (!ImGui::Begin(ui::tr("问题###problems"), workspace_.open("problems"))) {
        ImGui::End();
        return;
    }
    const auto metrics = ui::UiMetrics::fromScale(dpi_);
    const bool compact = ImGui::GetContentRegionAvail().y < metrics.compactPanelHeight;
    if (!compact) ui::sectionHeading(ui::tr("问题列表"), ui::tr("选择记录可定位关联资源或场景对象。"));
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(ui::tr("搜索问题"));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1);
    ui::inputText("##search", problemSearch_);
    observeWidget("problems.search");

    const auto report = session_->diagnostics().query({{"text", problemSearch_}});
    const auto summary = [&] {
        ImGui::TextDisabled(ui::tr("记录容量：%u | 丢弃记录：%u"), report.at("capacity").get<unsigned>(),
                            report.at("dropped").get<unsigned>());
    };
    if (!compact) summary();
    if (report.at("entries").empty()) ImGui::TextDisabled("%s", ui::tr("当前没有匹配的问题"));
    for (const auto& problem : report.at("entries")) {
        const auto& id = problem.at("id").get_ref<const std::string&>();
        const auto& text = problem.at("message").get_ref<const std::string&>();
        const auto line = text.substr(0, text.find_first_of("\r\n"));
        ImGui::PushID(id.c_str());
        if (ImGui::Selectable((line + "###location").c_str())) {
            const auto result = session_->edit("diagnostic.reveal", {{"id", id}});
            if (result) notifications_.toasts.post("problem-location", ui::tr("已定位问题"), ui::StatusKind::Info);
            else notifications_.toasts.post("problem-error", ui::tr("无法定位，请检查文档或对象是否仍然存在。"),
                                              ui::StatusKind::Warning);
        }
        observeWidget("problem." + id);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
        if (!problem.at("path").get_ref<const std::string&>().empty())
            ImGui::TextWrapped("%s : %u", problem.at("path").get_ref<const std::string&>().c_str(),
                               problem.at("line").get<unsigned>());
        if (problem.at("occurrences").get<unsigned>() > 1)
            ImGui::TextDisabled(ui::tr("出现次数：%u"), problem.at("occurrences").get<unsigned>());
        const auto observe = [this](const auto& widget) { observeWidget(widget); };
        ui::advancedInfo("problem.advanced." + id, observe, [&] {
            const auto detail = [&](const char* key, const char* label) {
                ui::readOnlyInfo(ui::tr(label), problem.at(key).get_ref<const std::string&>(),
                    "problem.copy." + id + "." + key, observe, [this](const auto& value) { notifications_.copyId(value); });
            };
            detail("source", "诊断来源");
            detail("code", "诊断代码");
            detail("node", "对象标识");
            detail("asset", "资源标识");
            ImGui::TextWrapped("%s", text.c_str());
        });
        ImGui::Separator();
        ImGui::PopID();
    }
    if (compact) summary();
    ImGui::End();
}

} // namespace azurerender
#endif
