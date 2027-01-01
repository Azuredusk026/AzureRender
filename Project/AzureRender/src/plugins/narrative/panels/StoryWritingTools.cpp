#include "StoryWritingTools.hpp"
#include "StoryControls.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginUi.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include "ui/localization/Localization.hpp"

namespace azurerender {
bool story::menuItem(const NodeEdit& edit,const char* key,const char* name,const char* help,bool enabled,bool checked) {
    const bool clicked=ImGui::MenuItem(name,nullptr,checked,enabled);
    edit.ui.observe(key);
    hint(ui::ScopedDisabled::reason() ? ui::ScopedDisabled::reason() : help);
    return clicked;
}

void story::drawWritingTools(const NodeEdit& ctx,const nlohmann::json& snapshot,Tool action) {
    const auto& document=snapshot.at("document");
    const auto exportText = [&](bool chapters, const std::string& target) {
        const auto result = ctx.session.edit("story.locale.export", {{"byChapter",chapters},{"locale",target}});
        if (!result) { ctx.error = ctx.session.lastError(); return; }
        ctx.error.clear();
        const auto& info = result.value;
        auto report = info.at("count").dump() + (story::label(" strings, "," 條文案，")) +
                      info.at("modules").dump() + (story::label(" modules"," 個模組"));
        if (info.contains("missing"))
            report += (story::label(", missing ","，待譯 ")) + info.at("missing").dump() +
                      (story::label(", unmatched ","，待核對 ")) + info.at("unmatched").dump();
        ctx.session.log(report + "  " + info.at("path").get<std::string>());
    };
    if (action==Tool::Export) exportText(false,{});
    if (action==Tool::Split) ctx.apply("story.source.split",nlohmann::json::object());
    if (action==Tool::Translation) ImGui::OpenPopup("##localeKit");
    if (ImGui::BeginPopup("##localeKit")) {
        ImGui::TextDisabled("%s",story::label("Export a new folder in Translations","匯出至 Translations 下的新資料夾"));
        if (menuItem(ctx,"story.locale.kit.source",label("Source by Chapter","按章匯出原文"),
                     label("Export the original strings grouped by chapter.","按章節匯出原文字串。"))) exportText(true,{});
        if (document.contains("localization")) {
            const auto& config = document.at("localization");
            ImGui::Separator();
            ImGui::TextDisabled("%s", story::label("Keep translations and list missing keys","保留已有譯文並列出待譯項"));
            for (const auto& language : config.at("languages")) {
                const auto id = language.at("id").get<std::string>();
                if (id == config.at("source")) continue;
                const auto name = language.at("name").get<std::string>() + "  (" + id + ")";
                ImGui::PushID(id.c_str());
                if (ImGui::MenuItem(name.c_str())) exportText(true, id);
                ctx.ui.observe("story.locale.kit.target." + id);
                hint(label("Export this language and list missing translations.","匯出此語言並列出缺少的譯文。"));
                ImGui::PopID();
            }
        }
        ImGui::EndPopup();
    }
}
} // namespace azurerender
