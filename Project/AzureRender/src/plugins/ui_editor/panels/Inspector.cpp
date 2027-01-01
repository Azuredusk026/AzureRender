#include "Inspector.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <cstring>

namespace azurerender::ui_editor {

bool input(const PanelView& view, const char* label, const std::string& widget, std::string& value,
           const std::string& hint, bool multiline) {
    std::vector<char> buffer(std::max<std::size_t>(value.size() + 1, multiline ? 65537 : 4097));
    std::memcpy(buffer.data(), value.data(), value.size());
    ImGui::PushID(widget.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(ui::tr(label));
    if (!multiline) ImGui::SameLine(88 * view.ui.dpi);
    ImGui::SetNextItemWidth(-1);
    const bool enter = multiline ?
        ImGui::InputTextMultiline("##value", buffer.data(), buffer.size(), {-1, 72 * view.ui.dpi},
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine) :
        ImGui::InputTextWithHint("##value", hint.c_str(), buffer.data(), buffer.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    view.ui.observe("ui." + widget);
    const bool changed = (enter || ImGui::IsItemDeactivatedAfterEdit()) && value != buffer.data();
    if (changed) value = buffer.data();
    ImGui::PopID();
    return changed;
}

namespace {
void toolbar(const PanelView& view, Canvas& c) {
    bool enabled = c.enabled, snap = c.snap, guides = c.guides;
    if (ImGui::Checkbox(ui::tr("Preview"), &enabled)) view.run("ui.canvas", {{"enabled", enabled}});
    view.ui.observe("ui.preview");
    ImGui::SameLine();
    if (ImGui::Checkbox(ui::tr("Snap"), &snap)) view.run("ui.canvas", {{"snap", snap}});
    view.ui.observe("ui.snap");
    ImGui::SameLine();
    if (ImGui::Checkbox(ui::tr("Guides"), &guides)) view.run("ui.canvas", {{"guides", guides}});
    view.ui.observe("ui.guides");
    struct Size { const char* name; int w, h; };
    constexpr Size sizes[] = {{"16:9", 1280, 720}, {"16:10", 1280, 800}, {"9:16", 720, 1280}};
    for (const auto& preset : sizes) {
        if (&preset != sizes) ImGui::SameLine();
        const bool selected = c.width == preset.w && c.height == preset.h;
        if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        if (view.button(preset.name, std::string("size.") + preset.name))
            view.run("ui.canvas", {{"width", preset.w}, {"height", preset.h}});
        if (selected) ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%d x %d", c.width, c.height);
    if (!c.error.empty()) ImGui::TextWrapped("%s", ui::tr(c.error.c_str()));
    if (!c.frame.warnings.empty() && ImGui::TreeNode(ui::tr("RmlUi messages"))) {
        for (const auto& message : c.frame.warnings) ImGui::TextWrapped("%s", message.c_str());
        ImGui::TreePop();
    }
}

void anchorsGrid(const PanelView& view, const Anchor& active) {
    if (!ImGui::BeginTable("presets", 3, ImGuiTableFlags_SizingStretchSame)) return;
    const char* names[] = {"Top L", "Top", "Top R", "Left", "Center", "Right",
                           "Bottom L", "Bottom", "Bottom R", "Stretch X", "Stretch Y", "Fill"};
    for (int i = 0; i < 12; ++i) {
        const auto& p = anchors()[i];
        ImGui::TableNextColumn();
        const bool selected = &p == &active;
        if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.23f, .38f, .69f, 1));
        if (view.button(names[i], std::string("anchor.") + p.name, true, {-1, 0}))
            view.run("ui.anchor", {{"name", p.name}});
        if (selected) ImGui::PopStyleColor();
    }
    ImGui::EndTable();
}

void placement(const PanelView& view, Canvas& c, const Measurement& box) {
    auto target = box.border;
    const auto& active = c.current(view.doc);
    if (ImGui::BeginTable("placement", 2, ImGuiTableFlags_SizingStretchSame)) {
        const char* names[] = {"X", "Y", "W", "H"};
        for (int i = 0; i < 4; ++i) {
            ImGui::TableNextColumn();
            ImGui::PushID(i);
            ImGui::SetNextItemWidth(-1);
            const auto format = std::string(names[i]) + "   %.1f px";
            if (ImGui::DragFloat("##px", &target[i], 1, i < 2 ? -16384.f : 1.f, 16384.f,
                                 format.c_str(), ImGuiSliderFlags_AlwaysClamp)) {
                const auto merge = "ui.rect." + std::to_string(view.doc.selection()) + names[i];
                view.run("ui.patch", c.placement(view.doc, target, active), merge);
            }
            view.ui.observe(std::string("ui.rect.") + names[i]);
            if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled(ui::tr("Anchor  /  %s"), ui::tr(active.name));
    anchorsGrid(view, active);
}

void bindings(const PanelView& view, const UiDocumentModel& model, Key key) {
    const auto& element = model.at(key);
    for (const auto* name : {"id", "class", "data-action", "data-bind"}) {
        auto value = element.get(name);
        if (input(view, name, std::string("attr.") + name, value))
            view.run("ui.patch", {{"attributes", {{name, value}}}});
    }
    if (auto text = model.text(key); text && input(view, "Text", "text", *text, {}, true))
        view.run("ui.patch", {{"text", *text}});
    if (element.tag == "input") for (const auto* name : {"type", "value", "placeholder"}) {
        auto value = element.get(name);
        if (input(view, name, std::string("attr.") + name, value))
            view.run("ui.patch", {{"attributes", {{name, value}}}});
    }
}
} // namespace

void inspector(const PanelView& view) {
    auto& c = canvas(view.session);
    toolbar(view, c);
    const auto model = view.doc.model();
    const auto key = view.doc.selection();
    const auto& element = model->at(key);
    ImGui::PushID(static_cast<int>(key));
    ImGui::SeparatorText((element.tag + "   " + element.get("id")).c_str());
    const auto* box = c.frame.find(key);
    if (box && box->visible && key != model->root() && ImGui::CollapsingHeader(ui::tr("Layout"), ImGuiTreeNodeFlags_DefaultOpen))
        placement(view, c, *box);
    if (ImGui::CollapsingHeader(ui::tr("Content & bindings"), ImGuiTreeNodeFlags_DefaultOpen)) bindings(view, *model, key);
    inspectStyles(view, c, box, *model);
    if (ImGui::CollapsingHeader(ui::tr("Atlas & nine-slice"))) inspectAtlas(view, element);
    ImGui::PopID();
}
} // namespace azurerender::ui_editor
