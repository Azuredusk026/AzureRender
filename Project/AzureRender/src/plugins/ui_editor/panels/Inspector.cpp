#include "Inspector.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Containers.hpp"
#include <algorithm>
#include <cstring>

namespace azurerender::ui_editor {

bool input(const PanelView& view, const char* label, const std::string& widget, std::string& value,
           const std::string& placeholder, bool multiline) {
    bool changed = false;
    view.property(widget, label, [&] {
        std::vector<char> buffer(std::max<std::size_t>(value.size() + 1, multiline ? 65537 : 4097));
        std::memcpy(buffer.data(), value.data(), value.size());
        const bool enter = multiline ?
            ImGui::InputTextMultiline("##value", buffer.data(), buffer.size(), {-1, 72 * view.ui.dpi},
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine) :
            ImGui::InputTextWithHint("##value", placeholder.c_str(), buffer.data(), buffer.size(),
                                     ImGuiInputTextFlags_EnterReturnsTrue);
        view.ui.observe("ui." + widget);
        changed = (enter || ImGui::IsItemDeactivatedAfterEdit()) && value != buffer.data();
        if (changed) value = buffer.data();
        if (multiline) hint(caption("Press Enter to apply or Ctrl+Enter for a new line.",
                                    "按 Enter 套用，按 Ctrl+Enter 換行。"));
    });
    return changed;
}

namespace {
struct Size { const char* name; int w, h; };
constexpr Size sizes[] = {{"16:9", 1280, 720}, {"16:10", 1280, 800}, {"9:16", 720, 1280}};

void presets(const PanelView& view, Canvas& c) {
    for (const auto& preset : sizes) {
        const auto label = std::string(preset.name) + "   " + std::to_string(preset.w) + " × " + std::to_string(preset.h);
        if (view.menuItem(label.c_str(), std::string("size.") + preset.name,
                          caption("Set the preview canvas size.", "設定預覽畫布大小。"), nullptr,
                          c.width == preset.w && c.height == preset.h))
            view.run("ui.canvas", {{"width", preset.w}, {"height", preset.h}});
    }
}

void toolbar(const PanelView& view, Canvas& c) {
    if (ui::beginToolbarStrip("##canvas-tools")) {
        const auto start = ImGui::GetCursorScreenPos();
        const auto gap = ImGui::GetStyle().ItemSpacing.x;
        const auto overflowX = start.x + ImGui::GetContentRegionAvail().x - 1.2F * ImGui::GetFrameHeight();
        const auto* preview = ui::tr("Preview");
        const auto* previewTip = caption("Show the UI Document in Scene.", "在場景檢視中顯示 UI 文件。");
        const auto* snap = caption("Snap", "吸附");
        const auto* snapTip = caption("Snap to nearby edges and centers.", "吸附到鄰近的邊緣和中心。");
        const bool showPreview = overflowX - start.x >= ui::buttonWidth(preview) + gap;
        const auto room = overflowX - start.x - ui::buttonWidth(preview) - gap;
        const auto sizeWidth = ui::buttonWidth("16:10") + ImGui::GetFrameHeight();
        const bool showSize = room >= sizeWidth + gap;
        const bool showSnap = room >= sizeWidth + ui::buttonWidth(snap) + 2 * gap;
        if (showPreview && view.button(preview, "preview", previewTip, nullptr, {}, ui::ButtonVariant::Toolbar, c.enabled))
            view.run("ui.canvas", {{"enabled", !c.enabled}});
        if (showSize) {
            auto* ratio = caption("Custom", "自訂");
            for (const auto& size : sizes)
                if (size.w == c.width && size.h == c.height) ratio = size.name;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(sizeWidth);
            if (ImGui::BeginCombo("##size", ratio)) {
                presets(view, c);
                ImGui::EndCombo();
            }
            view.ui.observe("ui.size");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip(caption("Preview size   %d × %d", "預覽大小   %d × %d"), c.width, c.height);
        }
        if (showSnap) {
            ImGui::SameLine();
            if (view.button(snap, "snap", snapTip, nullptr, {}, ui::ButtonVariant::Toolbar, c.snap))
                view.run("ui.canvas", {{"snap", !c.snap}});
        }
        if (showPreview) ImGui::SameLine();
        ImGui::SetCursorScreenPos({std::max(start.x, overflowX), start.y});
        ui::toolbarOverflowMenu("##preview-options", [&] {
            if (!showPreview && view.menuItem(preview, "preview", previewTip, nullptr, c.enabled))
                view.run("ui.canvas", {{"enabled", !c.enabled}});
            if (!showSnap && view.menuItem(snap, "snap", snapTip, nullptr, c.snap))
                view.run("ui.canvas", {{"snap", !c.snap}});
            if (view.menuItem(caption("Show Guides", "顯示參考線"), "guides",
                    caption("Show alignment guides and distances on the canvas.", "在畫布上顯示對齊參考線和距離。"),
                    nullptr, c.guides)) view.run("ui.canvas", {{"guides", !c.guides}});
            if (!showSize) {
                ImGui::SeparatorText(caption("Preview Size", "預覽大小"));
                presets(view, c);
            }
        }, caption("Canvas settings", "畫布設定"));
        view.ui.observe("ui.inspector.overflow");
    }
    ui::endToolbarStrip();
    view.ui.observe("ui.inspector.toolbar");
}

void placement(const PanelView& view, Canvas& c, const Measurement& box) {
    auto target = box.border;
    const auto& active = c.current(view.doc);
    const char* ids[] = {"X", "Y", "W", "H"};
    const char* labels[] = {caption("Position X", "水平位置"), caption("Position Y", "垂直位置"),
                            ui::tr("Width"), ui::tr("Height")};
    for (int i = 0; i < 4; ++i) {
        const auto key = std::string("rect.") + ids[i];
        view.property(key, labels[i], [&] {
            if (ImGui::DragFloat("##px", &target[i], 1, i < 2 ? -16384.f : 1.f, 16384.f, "%.1f px", ImGuiSliderFlags_AlwaysClamp)) {
                const auto merge = "ui.rect." + std::to_string(view.doc.selection()) + ids[i];
                view.run("ui.patch", c.placement(view.doc, target, active), merge);
            }
            view.ui.observe("ui." + key);
            if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
        });
    }
    view.property("anchor", caption("Anchor", "錨點"), [&] {
        const char* names[] = {caption("Top Left", "左上"), caption("Top", "上方"), caption("Top Right", "右上"),
            caption("Left", "左側"), caption("Center", "置中"), caption("Right", "右側"),
            caption("Bottom Left", "左下"), caption("Bottom", "下方"), caption("Bottom Right", "右下"),
            caption("Stretch Horizontally", "水平延展"), caption("Stretch Vertically", "垂直延展"), caption("Fill", "填滿")};
        if (ImGui::BeginCombo("##preset", names[&active - anchors().data()])) {
            for (std::size_t i = 0; i < anchors().size(); ++i) {
                const auto& preset = anchors()[i];
                if (ImGui::Selectable(names[i], &preset == &active)) view.run("ui.anchor", {{"name", preset.name}});
                view.ui.observe(std::string("ui.anchor.") + preset.name);
                hint(caption("Align to the parent container.", "相對父容器對齊。"));
            }
            ImGui::EndCombo();
        }
        view.ui.observe("ui.anchor");
        hint(caption("Choose an alignment or stretch preset.", "選取對齊或延展預設。"));
    });
}

void bindings(const PanelView& view, const UiDocumentModel& model, Key key) {
    const auto& element = model.at(key);
    const auto attribute = [&](const char* label, const char* name) {
        auto value = element.get(name);
        if (input(view, label, std::string("attr.") + name, value))
            view.run("ui.patch", {{"attributes", {{name, value}}}});
    };
    attribute(caption("Element ID", "元素識別碼"), "id");
    attribute(caption("Style Class", "樣式類別"), "class");
    attribute(caption("Action", "動作"), "data-action");
    attribute(caption("Data Binding", "資料繫結"), "data-bind");
    if (auto text = model.text(key); text && input(view, caption("Text", "文字"), "text", *text, {}, true))
        view.run("ui.patch", {{"text", *text}});
    if (element.tag == "input") {
        attribute(caption("Input Type", "輸入類型"), "type");
        attribute(caption("Value", "值"), "value");
        attribute(caption("Placeholder", "預留文字"), "placeholder");
    }
}
} // namespace

void inspector(const PanelView& view) {
    auto& c = canvas(view.session);
    toolbar(view, c);
    ui::ChildScope properties("##properties");
    if (!properties) return;
    if (!c.error.empty()) ImGui::TextWrapped("%s", ui::tr(c.error.c_str()));
    if (!c.frame.warnings.empty() && ImGui::TreeNode(caption("Preview Messages", "預覽訊息"))) {
        for (const auto& message : c.frame.warnings) ImGui::TextWrapped("%s", message.c_str());
        ImGui::TreePop();
    }
    const auto model = view.doc.model();
    const auto key = view.doc.selection();
    const auto& element = model->at(key);
    ui::ScopedId id(static_cast<int>(key));
    ImGui::SeparatorText((element.tag + "   " + element.get("id")).c_str());
    const auto* box = c.frame.find(key);
    if (box && box->visible && key != model->root() && ImGui::CollapsingHeader(ui::tr("Layout"), ImGuiTreeNodeFlags_DefaultOpen))
        placement(view, c, *box);
    if (ImGui::CollapsingHeader(caption("Content & Bindings", "內容和繫結"), ImGuiTreeNodeFlags_DefaultOpen))
        bindings(view, *model, key);
    inspectStyles(view, c, box, *model);
    if (ImGui::CollapsingHeader(caption("Atlas & Nine-Slice", "圖集和九宮格"))) inspectAtlas(view, element);
}
} // namespace azurerender::ui_editor
