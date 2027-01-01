#include "Panel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Containers.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>

namespace azurerender::ui_editor {
namespace {
struct Drag { Key key; std::uint64_t generation; };
void contextMenu(const PanelView& view, const UiDocumentModel& model, Key key, bool background) {
    const auto parent = background ? model.root() : key;
    const bool container = model.at(parent).container();
    const bool editable = key != model.root();
    const bool add = ImGui::BeginMenu(ui::tr("Add Child Element"), container);
    view.ui.observe("ui.context.add");
    ui::disabledHint(!container, ui::tr("This element cannot contain children."));
    if (add) {
        for (const auto& item : palette()) {
            if (ImGui::MenuItem(ui::tr(item.title)))
                view.run("ui.insert", {{"kind", item.kind}, {"parent", parent}});
            view.ui.observe(std::string("ui.context.add.") + item.kind);
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem(ui::tr("Duplicate"), nullptr, false, editable))
        view.run("ui.duplicate", {{"key", key}});
    view.ui.observe("ui.context.duplicate");
    ui::disabledHint(!editable, ui::tr("Select an element below the document root."));
    if (ImGui::MenuItem(ui::tr("Delete"), nullptr, false, editable))
        view.run("ui.remove", {{"key", key}});
    view.ui.observe("ui.context.delete");
    ui::disabledHint(!editable, ui::tr("Select an element below the document root."));
}

void tree(const PanelView& view, const UiDocumentModel& model, Key key) {
    const auto& e = model.at(key);
    const auto id = e.get("id");
    std::string label = e.tag;
    if (!id.empty()) label += "  #" + id;
    else if (auto content = model.text(key); content && !content->empty()) label += "  " + *content;
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (e.children.empty()) flags |= ImGuiTreeNodeFlags_Leaf;
    else flags |= ImGuiTreeNodeFlags_DefaultOpen;
    if (view.doc.selection() == key) flags |= ImGuiTreeNodeFlags_Selected;
    ImGui::PushID(static_cast<int>(key));
    const bool expanded = ImGui::TreeNodeEx("node", flags, "%s", label.c_str());
    view.ui.observe("ui.node." + std::to_string(key));
    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) view.run("ui.select", {{"key", key}});
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && view.doc.selection() != key)
        view.run("ui.select", {{"key", key}});
    if (ImGui::BeginPopupContextItem("##element-actions")) {
        contextMenu(view, model, key, false);
        ImGui::EndPopup();
    }
    if (key != model.root() && ImGui::BeginDragDropSource()) {
        const Drag value{key, view.doc.generation()};
        ImGui::SetDragDropPayload("AZURE_UI_ELEMENT", &value, sizeof(value), ImGuiCond_Once);
        ImGui::TextUnformatted(label.c_str());
        ImGui::EndDragDropSource();
    }
    if (e.container() && ImGui::BeginDragDropTarget()) {
        if (const auto* payload = ImGui::AcceptDragDropPayload("AZURE_UI_ELEMENT")) {
            const auto& dragged = *static_cast<const Drag*>(payload->Data);
            view.run("ui.move", {{"key", dragged.key}, {"parent", key}, {"generation", dragged.generation}});
        }
        if (const auto* payload = ImGui::AcceptDragDropPayload("AZURE_UI_COMPONENT")) {
            view.run("ui.insert", {{"kind", static_cast<const char*>(payload->Data)}, {"parent", key}});
        }
        ImGui::EndDragDropTarget();
    }
    if (expanded) {
        for (auto child : e.children) tree(view, model, child);
        ImGui::TreePop();
    }
    ImGui::PopID();
}

void actions(const PanelView& view) {
    auto& doc = view.doc;
    const auto model = doc.model();
    const auto key = doc.selection();
    const auto parent = model->at(key).parent;
    const bool root = key == model->root();
    const auto& siblings = model->at(parent).children;
    const auto at = std::find(siblings.begin(), siblings.end(), key);
    const auto index = static_cast<std::size_t>(at - siblings.begin());
    const bool up = !root && index > 0;
    if (view.button("Up", "up", up)) view.run("ui.move", {{"parent", parent}, {"before", siblings[index - 1]}});
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Down")));
    if (view.button("Down", "down", !root && index + 1 < siblings.size())) {
        Json args{{"parent", parent}};
        if (index + 2 < siblings.size()) args["before"] = siblings[index + 2];
        view.run("ui.move", args);
    }
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("In")));
    if (view.button("In", "nest", up && model->at(siblings[index - 1]).container()))
        view.run("ui.move", {{"parent", siblings[index - 1]}});
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Out")));
    if (view.button("Out", "unnest", !root && parent != model->root())) {
        const auto outer = model->at(parent).parent;
        const auto& list = model->at(outer).children;
        const auto after = std::find(list.begin(), list.end(), parent) + 1;
        Json args{{"parent", outer}};
        if (after != list.end()) args["before"] = *after;
        view.run("ui.move", args);
    }
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Delete")));
    if (view.button("Delete", "delete", !root)) view.run("ui.remove");
}

} // namespace

void hierarchy(const PanelView& view) {
    actions(view);
    ImGui::Separator();
    const auto model = view.doc.model(); // Keep ranges alive when a drop publishes a replacement.
    ui::ChildScope area("elements", {}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    if (!area) return;
    tree(view, *model, model->root());
    if (model->at(model->root()).children.empty())
        ImGui::TextWrapped("%s", ui::tr("Right-click to add a child element or choose one from the Palette."));
    const auto start = ImGui::GetCursorScreenPos(), space = ImGui::GetContentRegionAvail();
    if (view.ui.observeRect && space.y > 0)
        view.ui.observeRect("ui.hierarchy.empty", {start.x, start.y, space.x, space.y});
    if (ImGui::BeginPopupContextWindow("##hierarchy-actions",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        contextMenu(view, *model, view.doc.selection(), true);
        ImGui::EndPopup();
    }
}

void drawPalette(const PanelView& view) {
    const auto model = view.doc.model();
    auto parent = view.doc.selection();
    if (!model->at(parent).container()) parent = model->at(parent).parent;
    ImGui::TextDisabled(ui::tr("Insert into  %s  %s"), model->at(parent).tag.c_str(), model->at(parent).get("id").c_str());
    const auto width = ImGui::GetContentRegionAvail().x;
    const auto columns = std::clamp(static_cast<int>(width / (118 * view.ui.dpi)), 1, 7);
    if (ImGui::BeginTable("components", columns)) {
        for (const auto& item : palette()) {
            ImGui::TableNextColumn();
            if (view.button(item.title, std::string("add.") + item.kind, true, {-1, 34 * view.ui.dpi}))
                view.run("ui.insert", {{"kind", item.kind}, {"parent", parent}});
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("AZURE_UI_COMPONENT", item.kind, std::char_traits<char>::length(item.kind) + 1);
                ImGui::TextUnformatted(ui::tr(item.title));
                ImGui::EndDragDropSource();
            }
        }
        ImGui::EndTable();
    }
    mockPanel(view);
}
} // namespace azurerender::ui_editor
