#include "Panel.hpp"
#include "../layout/Canvas.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>

namespace azurerender::ui_editor {
namespace {
void nextCell(float width) {
    const float edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= edge)
        ImGui::SameLine();
}

void choice(const PanelView& view, const char* field, const std::string& label, const std::string& current) {
    const bool active = current == label;
    if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.23f, .38f, .69f, 1));
    const auto name = std::string("mock.") + field + "." + label;
    ImGui::PushID(name.c_str());
    nextCell(ImGui::CalcTextSize(ui::tr(label.c_str())).x + 2 * ImGui::GetStyle().FramePadding.x);
    if (view.button(label.c_str(), name, !active)) view.run("ui.mock", {{field, label}});
    ImGui::PopID();
    if (active) ImGui::PopStyleColor();
}
} // namespace

void mockPanel(const PanelView& view) {
    auto& c = canvas(view.session);
    const auto& mock = c.mock;
    ImGui::SeparatorText(ui::tr("Mock bindings  /  Preview only"));
    const auto dpi = view.ui.dpi;
    ImGui::SetNextItemWidth(std::min(280.f * dpi, ImGui::GetContentRegionAvail().x));
    ImGui::InputText("##mockFile", c.mockFile.data(), c.mockFile.size());
    view.ui.observe("ui.mock.file");
    nextCell(95 * dpi);
    if (view.button("Load JSON", "mock.load")) view.run("ui.mock", {{"file", c.mockFile.data()}});
    nextCell(80 * dpi);
    bool active = mock.enabled;
    if (ImGui::Checkbox(ui::tr("Simulate"), &active)) view.run("ui.mock", {{"enabled", active}});
    view.ui.observe("ui.mock.enabled");
    if (!mock.file.empty()) {
        nextCell(74 * dpi);
        if (view.button("Unload", "mock.unload")) view.run("ui.mock", {{"file", ""}});
    }
    if (!mock.enabled) return;
    if (mock.languages) {
        nextCell(72 * dpi);
        ImGui::TextDisabled("%s", ui::tr("Language"));
        for (const auto& entry : *mock.languages) choice(view, "language", entry.first, mock.language);
        nextCell(36 * dpi);
        ImGui::TextDisabled("%s", ui::tr("Text"));
        for (auto name : {"normal", "long"}) choice(view, "length", name, mock.length);
    }
    nextCell(54 * dpi);
    ImGui::TextDisabled("%s", ui::tr("Button"));
    for (auto name : {"normal", "hover", "active", "disabled"}) choice(view, "state", name, mock.state);

    if (!c.enabled || !c.error.empty()) return;
    ImGui::TextDisabled("%s", ui::tr("Layout"));
    auto model = view.doc.model();
    unsigned count = 0;
    for (const auto& [key, box] : c.frame.boxes) {
        if (!box.visible || !box.issue() || !model->editable(key)) continue;
        const auto id = model->at(key).get("id");
        const auto name = (id.empty() ? model->at(key).tag + " " + std::to_string(key) : "#" + id)
            + "  /  " + ui::tr(box.outside ? "off canvas" : box.clipped ? "clipped" : "overflow");
        nextCell(ImGui::CalcTextSize(name.c_str()).x + 2 * ImGui::GetStyle().FramePadding.x);
        ImGui::PushID(static_cast<int>(key));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, .75f, .48f, 1));
        if (view.button(name.c_str(), "issue." + std::to_string(key))) view.run("ui.select", {{"key", key}});
        ImGui::PopStyleColor();
        ImGui::PopID();
        ++count;
    }
    if (!count) { ImGui::SameLine(); ImGui::TextDisabled("%s", ui::tr("No overflow")); }
}
} // namespace azurerender::ui_editor
