#include "NarrativeWorkspace.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender {
void NarrativeWorkspace::drawWritingTools(const nlohmann::json& document) {
    const bool chinese = ui::language()==ui::Language::Chinese;
    const auto exportText = [&](bool chapters, const std::string& target) {
        const auto result = session_->edit("story.locale.export", {{"byChapter",chapters},{"locale",target}});
        if (!result) { storyError_ = session_->lastError(); return; }
        storyError_.clear();
        const auto& info = result.value;
        auto report = info.at("count").dump() + (chinese ? " 条文案，" : " strings, ") +
                      info.at("modules").dump() + (chinese ? " 个模块" : " modules");
        if (info.contains("missing"))
            report += (chinese ? "，待译 " : ", missing ") + info.at("missing").dump() +
                      (chinese ? "，待核对 " : ", unmatched ") + info.at("unmatched").dump();
        session_->log(report + "  " + info.at("path").get<std::string>());
    };
    ui::nextToolbarItem(ui::buttonWidth("Export strings"));
    if (ui::button("Export strings")) exportText(false, {});
    observeWidget("story.locale.export");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(chinese ?
        "导出原文到 Translations。长篇自动分章，日志显示路径。" :
        "Export to Translations. Large projects split automatically. See the log for the path.");
    const char* kit = chinese ? "分章翻译" : "Translation kit";
    ui::nextToolbarItem(ui::buttonWidth(kit));
    if (ui::button(kit)) ImGui::OpenPopup("##localeKit");
    observeWidget("story.locale.kit");
    if (ImGui::BeginPopup("##localeKit")) {
        ImGui::TextDisabled("%s",chinese ? "导出到 Translations 下的新目录" : "Export a new folder in Translations");
        if (ImGui::MenuItem(chinese ? "按章导出原文" : "Source by chapter")) exportText(true, {});
        observeWidget("story.locale.kit.source");
        if (document.contains("localization")) {
            const auto& config = document.at("localization");
            ImGui::Separator();
            ImGui::TextDisabled("%s", chinese ? "保留已有译文并列出待译项" : "Keep translations and list missing keys");
            for (const auto& language : config.at("languages")) {
                const auto id = language.at("id").get<std::string>();
                if (id == config.at("source")) continue;
                const auto name = language.at("name").get<std::string>() + "  (" + id + ")";
                ImGui::PushID(id.c_str());
                if (ImGui::MenuItem(name.c_str())) exportText(true, id);
                observeWidget("story.locale.kit.target." + id);
                ImGui::PopID();
            }
        }
        ImGui::EndPopup();
    }
    const auto& modules=storySnapshot_.at("modules");
    if (modules.empty()) {
        ui::nextToolbarItem(ui::buttonWidth("Split chapters"));
        if (ui::button("Split chapters")) {
            if (session_->edit("story.source.split")) { storySnapshotRevision_=0; storyError_.clear(); }
            else storyError_=session_->lastError();
        }
        observeWidget("story.source.split");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Create one file per chapter. Existing files are protected. Undo rejoins the story.");
    } else {
        ui::nextToolbarItem(ui::buttonWidth("256 files"));
        ImGui::TextDisabled("%zu files",modules.size());
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            for (const auto& path : modules) ImGui::TextUnformatted(path.get_ref<const std::string&>().c_str());
            ImGui::EndTooltip();
        }
    }
}
} // namespace azurerender
