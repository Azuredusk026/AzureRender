#include "StoryWritingTools.hpp"
#include "StoryLabels.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender {
void story::drawWritingTools(const NodeEdit& ctx,const nlohmann::json& snapshot) {
    const auto& document=snapshot.at("document");
    const auto exportText = [&](bool chapters, const std::string& target) {
        const auto result = ctx.session.edit("story.locale.export", {{"byChapter",chapters},{"locale",target}});
        if (!result) { ctx.error = ctx.session.lastError(); return; }
        ctx.error.clear();
        const auto& info = result.value;
        auto report = info.at("count").dump() + (story::label(" strings, "," 條文案，")) +
                      info.at("modules").dump() + (story::label(" modules"," 個模塊"));
        if (info.contains("missing"))
            report += (story::label(", missing ","，待譯 ")) + info.at("missing").dump() +
                      (story::label(", unmatched ","，待核對 ")) + info.at("unmatched").dump();
        ctx.session.log(report + "  " + info.at("path").get<std::string>());
    };
    ui::nextToolbarItem(ui::buttonWidth(story::label("Export strings","匯出字串")));
    if (ui::button(story::label("Export strings","匯出字串"))) exportText(false, {});
    ctx.ui.observe("story.locale.export");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip(story::label("Export to Translations. Large projects split automatically. See the log for the path.","導出原文到 Translations。長篇自動分章，日志顯示路徑。"));
    const char* kit = story::label("Translation kit","分章翻譯");
    ui::nextToolbarItem(ui::buttonWidth(kit));
    if (ui::button(kit)) ImGui::OpenPopup("##localeKit");
    ctx.ui.observe("story.locale.kit");
    if (ImGui::BeginPopup("##localeKit")) {
        ImGui::TextDisabled("%s",story::label("Export a new folder in Translations","導出到 Translations 下的新目錄"));
        if (ImGui::MenuItem(story::label("Source by chapter","按章導出原文"))) exportText(true, {});
        ctx.ui.observe("story.locale.kit.source");
        if (document.contains("localization")) {
            const auto& config = document.at("localization");
            ImGui::Separator();
            ImGui::TextDisabled("%s", story::label("Keep translations and list missing keys","保留已有譯文并列出待譯項"));
            for (const auto& language : config.at("languages")) {
                const auto id = language.at("id").get<std::string>();
                if (id == config.at("source")) continue;
                const auto name = language.at("name").get<std::string>() + "  (" + id + ")";
                ImGui::PushID(id.c_str());
                if (ImGui::MenuItem(name.c_str())) exportText(true, id);
                ctx.ui.observe("story.locale.kit.target." + id);
                ImGui::PopID();
            }
        }
        ImGui::EndPopup();
    }
    const auto& modules=snapshot.at("modules");
    if (modules.empty()) {
        ui::nextToolbarItem(ui::buttonWidth(story::label("Split chapters","分割章節")));
        if (ui::button(story::label("Split chapters","分割章節"))) {
            if (ctx.session.edit("story.source.split")) { ctx.revision=0; ctx.error.clear(); }
            else ctx.error=ctx.session.lastError();
        }
        ctx.ui.observe("story.source.split");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(story::label("Create one file per chapter. Existing files are protected. Undo rejoins the story.","每章建立一個檔案。保留現有檔案，復原可合併故事。"));
    } else {
        ui::nextToolbarItem(ui::buttonWidth(story::label("256 files","256 個檔案")));
        ImGui::TextDisabled(story::label("%zu files","%zu 個檔案"),modules.size());
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            for (const auto& path : modules) ImGui::TextUnformatted(path.get_ref<const std::string&>().c_str());
            ImGui::EndTooltip();
        }
    }
}
} // namespace azurerender
