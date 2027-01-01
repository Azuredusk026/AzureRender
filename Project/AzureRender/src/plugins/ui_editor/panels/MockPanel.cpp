#include "Panel.hpp"
#include "../layout/Canvas.hpp"
#include "editor/EditorSession.hpp"
#include <vector>

namespace azurerender::ui_editor {
namespace {
using Choice = std::pair<std::string, std::string>;

void options(const PanelView& view, const char* field, const char* label, const std::string& current,
             const std::vector<Choice>& choices) {
    const auto widget = std::string("mock.") + field;
    view.property(widget, label, [&] {
        auto display = current;
        for (const auto& [value, text] : choices)
            if (value == current) display = text;
        if (ImGui::BeginCombo("##choice", display.c_str())) {
            for (const auto& [value, text] : choices) {
                if (ImGui::Selectable(text.c_str(), current == value)) view.run("ui.mock", {{field, value}});
                view.ui.observe("ui." + widget + "." + value);
                hint(caption("Apply to the preview only.", "只套用至預覽。"));
            }
            ImGui::EndCombo();
        }
        view.ui.observe("ui." + widget);
        hint(caption("Choose a preview value without editing the document.", "只變更預覽值，保留文件內容。"));
    });
}
} // namespace

void mockPanel(const PanelView& view) {
    auto& c = canvas(view.session);
    const auto& mock = c.mock;
    ImGui::SeparatorText(caption("Preview Data", "預覽資料"));
    view.property("mock.file", caption("Data File", "資料檔案"), [&] {
        ImGui::InputTextWithHint("##file", "assets:/bindings.json", c.mockFile.data(), c.mockFile.size());
        view.ui.observe("ui.mock.file");
    });
    if (view.button(caption("Load JSON", "載入 JSON"), "mock.load",
            caption("Load sample text from a project JSON file.", "從專案的 JSON 檔案載入範例文字。"),
            !c.mockFile[0] ? caption("Enter the project path first.", "請先輸入專案路徑。") : nullptr))
        view.run("ui.mock", {{"file", c.mockFile.data()}});
    if (!mock.file.empty()) {
        const auto* unload = caption("Unload", "卸載");
        ui::nextToolbarItem(ui::buttonWidth(unload));
        if (view.button(unload, "mock.unload", caption("Remove the sample data and restore the original preview.",
                                                      "移除範例資料並還原原始預覽。")))
            view.run("ui.mock", {{"file", ""}});
    }
    view.property("mock.enabled", caption("Simulate", "模擬"), [&] {
        bool active = mock.enabled;
        if (ImGui::Checkbox("##enabled", &active)) view.run("ui.mock", {{"enabled", active}});
        view.ui.observe("ui.mock.enabled");
        hint(caption("Preview sample text and button states.", "預覽範例文字和按鈕狀態。"));
    });
    if (!mock.enabled) return;
    if (mock.languages) {
        std::vector<Choice> languages;
        for (const auto& [code, sample] : *mock.languages)
            languages.emplace_back(code, code == "en" ? caption("English", "英文") :
                                         code == "zh" ? caption("Chinese", "中文") : code.c_str());
        options(view, "language", caption("Language", "語言"), mock.language, languages);
        options(view, "length", caption("Text Length", "文字長度"), mock.length,
                {{"normal", caption("Normal", "一般")}, {"long", caption("Long", "長文字")}});
    }
    options(view, "state", caption("Button State", "按鈕狀態"), mock.state, {
        {"normal", caption("Normal", "一般")}, {"hover", caption("Hovered", "游標停留")},
        {"active", caption("Pressed", "按下")}, {"disabled", caption("Disabled", "停用")}});

    if (!c.enabled || !c.error.empty()) return;
    ImGui::SeparatorText(ui::tr("Layout"));
    const auto model = view.doc.model();
    bool issues = false;
    for (const auto& [key, box] : c.frame.boxes) {
        if (!box.visible || !box.issue() || !model->editable(key)) continue;
        const auto id = model->at(key).get("id");
        const auto name = (id.empty() ? model->at(key).tag + " " + std::to_string(key) : "#" + id)
            + "  /  " + (box.outside ? caption("Outside Canvas", "超出畫布") :
                         box.clipped ? caption("Clipped", "遭到裁切") : caption("Overflow", "溢出"));
        ui::ScopedId scope(static_cast<int>(key));
        ui::ScopedStyle style;
        style.color(ImGuiCol_Text, {1, .75f, .48f, 1});
        if (view.button(name.c_str(), "issue." + std::to_string(key),
                        caption("Select this element to adjust its layout.", "選取此元素以調整版面配置。")))
            view.run("ui.select", {{"key", key}});
        issues = true;
    }
    if (!issues) ImGui::TextDisabled("%s", caption("No overflow", "沒有溢出"));
}
} // namespace azurerender::ui_editor
