#include "Inspector.hpp"
#include "../StyleSheet.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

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
        if (!box || !ImGui::BeginTable(name, 4, ImGuiTableFlags_SizingStretchSame)) return;
        // Store just the edited edge. Other sides may use dp, em or percentages.
        const char* edges[] = {"top", "right", "bottom", "left"};
        const char* formats[] = {"T %.1f", "R %.1f", "B %.1f", "L %.1f"};
        for (int i = 0; i < 4; ++i) {
            ImGui::TableNextColumn();
            const auto property = std::string(name) + "-" + edges[i];
            auto value = sides[(i + 1) % 4];
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat(("##" + property).c_str(), &value, .5f, minimum,
                                 8192.f, ui::tr(formats[i]), ImGuiSliderFlags_AlwaysClamp))
                write(property, pixels(value), true);
            view.ui.observe("ui.style." + property);
            if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s  %s", property.c_str(), computed(property).c_str());
        }
        ImGui::EndTable();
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
        ImGui::PushID(name);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(ui::tr(label));
        ImGui::SameLine(88 * view.ui.dpi);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::ColorEdit4("##color", rgba, ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_DisplayHex)) {
            const auto c = [&](int i) { return int(std::lround(255 * std::clamp(rgba[i], 0.f, 1.f))); };
            char buffer[12];
            std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x%02x", c(0), c(1), c(2), c(3));
            write(name, buffer, true);
        }
        view.ui.observe(std::string("ui.color.") + name);
        if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
        ImGui::PopID();
    }
};

bool target(const PanelView& view, Canvas& c, const UiDocumentModel& model) {
    auto& sheet = c.sheet;
    const auto& sheets = model.sources().sheets;
    if (sheets.empty()) { sheet.clear(); return true; }
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##destination", sheet.empty() ? ui::tr("Inline  /  This element") : sheet.c_str())) {
        if (ImGui::Selectable(ui::tr("Inline  /  This element"), sheet.empty())) sheet.clear();
        for (const auto& [href, data] : sheets) {
            if (ImGui::Selectable(href.c_str(), sheet == href)) {
                sheet = href;
                const auto& item = model.at(view.doc.selection());
                c.selector = item.get("id").empty() ? item.tag : "#" + item.get("id");
            }
        }
        ImGui::EndCombo();
    }
    if (sheet.empty()) return true;
    input(view, "Selector", "selector", c.selector);
    ImGui::TextColored({1, .77f, .46f, 1}, ui::tr("Shared rule  /  %s"), c.selector.c_str());
    return !c.selector.empty();
}
} // namespace

void inspectStyles(const PanelView& view, Canvas& c, const Measurement* box, const UiDocumentModel& model) {
    ImGui::SeparatorText(ui::tr("RCSS"));
    if (!target(view, c, model)) return;
    const StyleEditor style{view, c, box, c.sheet.empty() ? model.inlineStyle(view.doc.selection()) :
        rcss::rule(model.sources().sheets.at(c.sheet), c.selector)};
    if (ImGui::CollapsingHeader(ui::tr("Appearance"), ImGuiTreeNodeFlags_DefaultOpen)) {
        style.color("Fill", "background-color");
        style.color("Text", "color");
        auto opacity = style.computed("opacity");
        float value = opacity.empty() ? 1.f : std::strtof(opacity.c_str(), nullptr);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(ui::tr("Opacity"));
        ImGui::SameLine(88 * view.ui.dpi);
        ImGui::SetNextItemWidth(-1);
        if (ImGui::SliderFloat("##opacity", &value, 0, 1, "%.2f"))
            style.write("opacity", std::to_string(value), true);
        view.ui.observe("ui.opacity");
        if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
        style.text("Border", "border-width", "border-top-width");
        style.color("Stroke", "border-color", "border-top-color");
        style.text("Radius", "border-radius", "border-top-left-radius");
    }
    if (ImGui::CollapsingHeader(ui::tr("Typography"))) {
        style.text("Font", "font-family");
        style.text("Size", "font-size");
        style.text("Line height", "line-height");
        ImGui::TextUnformatted(ui::tr("Align"));
        for (const auto* align : {"left", "center", "right"}) {
            ImGui::SameLine();
            if (view.button(align, std::string("align.") + align)) style.write("text-align", align);
        }
        style.text("Wrap", "white-space");
        style.text("Truncate", "text-overflow");
    }
    if (ImGui::CollapsingHeader(ui::tr("Box model"))) {
        style.text("Position", "position");
        style.text("Left", "left");
        style.text("Top", "top");
        style.text("Right", "right");
        style.text("Bottom", "bottom");
        style.text("Width", "width");
        style.text("Height", "height");
        style.spacing("Padding", "padding", box ? box->padding : Rect{}, 0.f);
        style.spacing("Margin", "margin", box ? box->margins : Rect{}, -8192.f);
        style.text("Overflow X", "overflow-x");
        style.text("Overflow Y", "overflow-y");
    }
    if (!style.authored.empty() && ImGui::TreeNode(ui::tr("Authored declarations"))) {
        for (const auto& [name, raw] : style.authored) {
            ImGui::PushID(name.c_str());
            if (ImGui::SmallButton(ui::tr("Clear"))) style.write(name, "");
            ImGui::SameLine();
            ImGui::TextWrapped("%s  %s", name.c_str(), raw.c_str());
            ImGui::PopID();
        }
        ImGui::TreePop();
    }
}

void inspectAtlas(const PanelView& view, const Element& element) {
    if (element.tag == "img") {
        for (const char* key : {"src", "sprite"}) {
            auto value = element.get(key);
            if (input(view, key, std::string("attr.") + key, value)) view.run("ui.patch", {{"attributes", {{key, value}}}});
        }
        int crop[4]{};
        std::istringstream rect(element.get("rect"));
        for (auto& v : crop) rect >> v;
        ImGui::TextDisabled("%s", ui::tr("Crop   X  Y  W  H"));
        ImGui::SetNextItemWidth(-1);
        if (ImGui::DragInt4("##crop", crop, 1, 0, 32768)) {
            const auto r = [&](int i) { return std::to_string(crop[i]); };
            view.run("ui.patch", {{"attributes", {{"rect", r(0) + " " + r(1) + " " + r(2) + " " + r(3)}}}},
                     "ui.crop." + std::to_string(view.doc.selection()));
        }
        view.ui.observe("ui.crop");
        if (ImGui::IsItemDeactivatedAfterEdit()) view.session.edits().endContinuousEdit();
        if (view.button("Clear crop", "crop.reset", element.attributes.count("rect") != 0))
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
    ImGui::TextDisabled("%s", ui::tr("Nine-slice  /  @spritesheet"));
    input(view, "Outer", "atlas.outer", c.outer);
    input(view, "Inner", "atlas.inner", c.inner);
    input(view, "Edges", "atlas.edges", c.edges);
    if (view.button("Apply patch", "atlas.apply", !c.outer.empty() && !c.inner.empty())) {
        const auto value = "ninepatch(" + c.outer + ", " + c.inner + (c.edges.empty() ? "" : ", " + c.edges) + ") border-box";
        view.run("ui.patch", {{"styles", {{"decorator", value}}}});
    }
}
} // namespace azurerender::ui_editor
