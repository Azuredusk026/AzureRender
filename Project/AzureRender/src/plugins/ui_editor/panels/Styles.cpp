#include "Inspector.hpp"
#include "../StyleSheet.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string_view>

namespace azurerender::ui_editor {
namespace {
std::string field(const Fields& fields, const std::string& name) {
    auto it = fields.find(name);
    return it != fields.end() ? it->second : std::string{};
}

struct StyleEditor {
    const PanelView& view;
    Canvas& canvas;
    const Measurement* box;
    Fields authored;

    void write(const std::string& name, const std::string& value, bool continuous = false) const {
        const auto merge = continuous ? "ui.style." + std::to_string(view.doc.selection()) + "." +
            canvas.sheet + "." + canvas.selector + "." + name : std::string{};
        Json args{{"styles", {{name, value}}}};
        if (canvas.sheet.empty()) view.run("ui.patch", std::move(args), merge);
        else {
            args["href"] = canvas.sheet;
            args["selector"] = canvas.selector;
            view.run("ui.rule", std::move(args), merge);
        }
    }

    std::string computed(const std::string& name) const {
        return box ? field(box->computed, name) : std::string{};
    }
    void text(const char* label, const char* name, const char* fallback = nullptr) const {
        auto value = field(authored, name);
        if (input(view, label, std::string("style.") + name, value, computed(fallback ? fallback : name)))
            write(name, value);
    }
    void spacing(const char* label, const char* name, const Rect& sides, float minimum) const {
        text(label, name);
        if (!box) return;
        // A single edit only replaces that edge. Other edges can retain relative units.
        const char* edges[] = {"top", "right", "bottom", "left"};
        const char* labels[] = {caption("Top", "上方"), caption("Right", "右側"),
                                caption("Bottom", "下方"), caption("Left", "左側")};
        for (int i = 0; i < 4; ++i) {
            const auto property = std::string(name) + "-" + edges[i];
            view.property("style." + property, labels[i], [&] {
                auto value = sides[(i + 1) % 4];
                if (ImGui::DragFloat("##edge", &value, .5f, minimum, 8192.f, "%.1f px", ImGuiSliderFlags_AlwaysClamp))
                    write(property, pixels(value), true);
                view.ui.observe("ui.style." + property);
                if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  %s", property.c_str(), computed(property).c_str());
            });
        }
    }
    void color(const char* label, const char* name, const char* fallback = nullptr) const {
        auto value = field(authored, name);
        if (value.empty() || value[0] != '#' || (value.size() != 7 && value.size() != 9))
            value = computed(fallback ? fallback : name);
        float rgba[] = {1, 1, 1, 1};
        if (value.size() == 7 || value.size() == 9) for (size_t i = 0; i < value.size() / 2; ++i) {
            const auto* ch = value.data() + 1 + i * 2;
            unsigned part = 0;
            if (std::from_chars(ch, ch + 2, part, 16).ec == std::errc{}) rgba[i] = part / 255.f;
        }
        const auto widget = std::string("color.") + name;
        view.property(widget, label, [&] {
            if (ImGui::ColorEdit4("##color", rgba, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_DisplayHex)) {
                const auto channel = [&](int i) { return int(std::lround(255 * std::clamp(rgba[i], 0.f, 1.f))); };
                char buffer[12];
                std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x%02x", channel(0), channel(1), channel(2), channel(3));
                write(name, buffer, true);
            }
            view.ui.observe("ui." + widget);
            if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
        });
    }
};

bool target(const PanelView& view, Canvas& c, const UiDocumentModel& model) {
    auto& sheet = c.sheet;
    const auto& sheets = model.sources().sheets;
    if (sheets.empty()) { sheet.clear(); return true; }
    view.property("destination", caption("Style Source", "樣式來源"), [&] {
        const auto* local = caption("This Element", "此元素");
        if (ImGui::BeginCombo("##sheet", sheet.empty() ? local : sheet.c_str())) {
            if (ImGui::Selectable(local, sheet.empty())) sheet.clear();
            hint(caption("Edit this element only.", "只編輯此元素。"));
            for (const auto& [href, data] : sheets) {
                if (ImGui::Selectable(href.c_str(), sheet == href)) {
                    sheet = href;
                    const auto& item = model.at(view.doc.selection());
                    c.selector = item.get("id").empty() ? item.tag : "#" + item.get("id");
                }
                hint(caption("Edit a rule in this shared style sheet.", "編輯此共用樣式表中的規則。"));
            }
            ImGui::EndCombo();
        }
        view.ui.observe("ui.destination");
        hint(caption("Choose the element or a shared style sheet.", "選擇此元素或共用樣式表。"));
    });
    if (sheet.empty()) return true;
    input(view, caption("Selector", "選擇器"), "selector", c.selector);
    ImGui::TextColored({1, .77f, .46f, 1}, caption("Shared rule  /  %s", "共用規則  /  %s"), c.selector.c_str());
    return !c.selector.empty();
}
} // namespace

void inspectStyles(const PanelView& view, Canvas& c, const Measurement* box, const UiDocumentModel& model) {
    ImGui::SeparatorText(caption("Styles", "樣式"));
    if (!target(view, c, model)) return;
    const StyleEditor style{view, c, box, c.sheet.empty() ? model.inlineStyle(view.doc.selection()) :
        rcss::rule(model.sources().sheets.at(c.sheet), c.selector)};
    if (ImGui::CollapsingHeader(caption("Appearance", "外觀"), ImGuiTreeNodeFlags_DefaultOpen)) {
        style.color(caption("Fill", "填色"), "background-color");
        style.color(caption("Text", "文字"), "color");
        auto opacity = style.computed("opacity");
        float value = opacity.empty() ? 1.f : std::strtof(opacity.c_str(), nullptr);
        view.property("opacity", caption("Opacity", "不透明度"), [&] {
            if (ImGui::SliderFloat("##opacity", &value, 0, 1, "%.2f"))
                style.write("opacity", std::to_string(value), true);
            view.ui.observe("ui.opacity");
            if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
        });
        style.text(caption("Border Width", "邊框寬度"), "border-width", "border-top-width");
        style.color(caption("Border Color", "邊框顏色"), "border-color", "border-top-color");
        style.text(caption("Radius", "圓角"), "border-radius", "border-top-left-radius");
    }
    if (ImGui::CollapsingHeader(caption("Typography", "文字排版"))) {
        style.text(caption("Font", "字型"), "font-family");
        style.text(caption("Size", "大小"), "font-size");
        style.text(caption("Line Height", "行高"), "line-height");
        view.property("align", caption("Alignment", "對齊"), [&] {
            const auto current = style.computed("text-align");
            const char* values[] = {"left", "center", "right"};
            const char* labels[] = {caption("Left", "左側"), caption("Center", "置中"), caption("Right", "右側")};
            const auto* selected = current.empty() ? caption("Default", "預設") : current.c_str();
            for (int i = 0; i < 3; ++i)
                if (current == values[i]) selected = labels[i];
            if (ImGui::BeginCombo("##alignment", selected)) {
                for (int i = 0; i < 3; ++i) {
                    if (ImGui::Selectable(labels[i], current == values[i])) style.write("text-align", values[i]);
                    view.ui.observe(std::string("ui.align.") + values[i]);
                    hint(caption("Align text inside the element.", "調整元素內的文字對齊方式。"));
                }
                ImGui::EndCombo();
            }
            view.ui.observe("ui.align");
            hint(caption("Choose the text alignment.", "選取文字對齊方式。"));
        });
        style.text(caption("Wrap", "換行"), "white-space");
        style.text(caption("Text Overflow", "溢出文字"), "text-overflow");
    }
    if (ImGui::CollapsingHeader(caption("Box Model", "盒模型"))) {
        style.text(caption("Position", "定位方式"), "position");
        style.text(caption("Left", "左側"), "left");
        style.text(caption("Top", "上方"), "top");
        style.text(caption("Right", "右側"), "right");
        style.text(caption("Bottom", "下方"), "bottom");
        style.text(caption("Width", "寬度"), "width");
        style.text(caption("Height", "高度"), "height");
        style.spacing(caption("Padding", "內距"), "padding", box ? box->padding : Rect{}, 0.f);
        style.spacing(caption("Margin", "外距"), "margin", box ? box->margins : Rect{}, -8192.f);
        style.text(caption("Overflow X", "水平溢出"), "overflow-x");
        style.text(caption("Overflow Y", "垂直溢出"), "overflow-y");
    }
    if (!style.authored.empty() && ImGui::TreeNode(caption("Applied Styles", "已設定的樣式"))) {
        for (const auto& [name, raw] : style.authored) {
            ImGui::PushID(name.c_str());
            view.property("rule." + name, name.c_str(), [&] {
                if (view.button(caption("Clear", "清除"), "clear." + name,
                        caption("Remove this style declaration.", "移除此樣式宣告。"))) style.write(name, "");
                ImGui::SameLine();
                ImGui::TextWrapped("%s", raw.c_str());
            });
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
}

void inspectAtlas(const PanelView& view, const Element& element) {
    if (element.tag == "img") {
        for (const char* key : {"src", "sprite"}) {
            auto value = element.get(key);
            const auto* label = std::string_view(key) == "src" ? caption("Image Source", "圖片來源") : caption("Sprite", "精靈圖");
            if (input(view, label, std::string("attr.") + key, value))
                view.run("ui.patch", {{"attributes", {{key, value}}}});
        }
        int crop[4]{};
        std::istringstream rect(element.get("rect"));
        for (auto& v : crop) rect >> v;
        view.property("crop", caption("Crop", "裁切"), [&] {
            if (ImGui::DragInt4("##crop", crop, 1, 0, 32768)) {
                const auto r = [&](int i) { return std::to_string(crop[i]); };
                view.run("ui.patch", {{"attributes", {{"rect", r(0) + " " + r(1) + " " + r(2) + " " + r(3)}}}},
                         "ui.crop." + std::to_string(view.doc.selection()));
            }
            view.ui.observe("ui.crop");
            if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
            hint(caption("Left, top, width and height in pixels.", "左側、上方、寬度和高度，單位為像素。"));
        });
        if (view.button(caption("Clear Crop", "清除裁切"), "crop.reset",
                caption("Use the full image.", "使用完整圖片。"),
                element.attributes.count("rect") ? nullptr : caption("The image is not cropped.", "圖片尚未裁切。")))
            view.run("ui.patch", {{"attributes", {{"rect", ""}}}});
    }
    auto& c = canvas(view.session);
    const auto signature = view.doc.files().reference + "#" + std::to_string(view.doc.selection());
    const auto raw = field(view.doc.model()->inlineStyle(view.doc.selection()), "decorator");
    if (c.atlasKey != signature || c.lastDecorator != raw) {
        c.atlasKey = signature;
        c.lastDecorator = raw;
        c.outer.clear();
        c.inner.clear();
        c.edges = "1";
        if (raw.find("ninepatch(") == 0) {
            std::istringstream args(raw.substr(10, raw.find(')') - 10));
            std::getline(args >> std::ws, c.outer, ',');
            std::getline(args >> std::ws, c.inner, ',');
            if (args.good()) std::getline(args >> std::ws, c.edges);
        }
    }
    ImGui::TextDisabled("%s", caption("Nine-Slice Sprites", "九宮格精靈圖"));
    input(view, caption("Outer", "外框"), "atlas.outer", c.outer);
    input(view, caption("Inner", "內框"), "atlas.inner", c.inner);
    input(view, caption("Edges", "邊緣"), "atlas.edges", c.edges);
    if (view.button(caption("Apply Nine-Slice", "套用九宮格"), "atlas.apply",
                    caption("Apply the outer and inner sprites to this element.", "將外框和內框精靈圖套用到此元素。"),
                    c.outer.empty() || c.inner.empty() ? caption("Choose both sprites first.", "請先指定外框和內框。") : nullptr)) {
        const auto value = "ninepatch(" + c.outer + ", " + c.inner + (c.edges.empty() ? "" : ", " + c.edges) + ") border-box";
        view.run("ui.patch", {{"styles", {{"decorator", value}}}});
    }
}
} // namespace azurerender::ui_editor
