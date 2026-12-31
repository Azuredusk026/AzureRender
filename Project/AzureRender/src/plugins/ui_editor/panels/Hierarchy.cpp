#include "Panel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Containers.hpp"
#include <algorithm>
#include <array>

namespace azurerender::ui_editor {
namespace {
struct Drag { Key key; std::uint64_t generation; };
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
    ImGui::SameLine();
    if (view.button("Down", "down", !root && index + 1 < siblings.size())) {
        Json args{{"parent", parent}};
        if (index + 2 < siblings.size()) args["before"] = siblings[index + 2];
        view.run("ui.move", args);
    }
    ImGui::SameLine();
    if (view.button("In", "nest", up && model->at(siblings[index - 1]).container()))
        view.run("ui.move", {{"parent", siblings[index - 1]}});
    ImGui::SameLine();
    if (view.button("Out", "unnest", !root && parent != model->root())) {
        const auto outer = model->at(parent).parent;
        const auto& list = model->at(outer).children;
        const auto after = std::find(list.begin(), list.end(), parent) + 1;
        Json args{{"parent", outer}};
        if (after != list.end()) args["before"] = *after;
        view.run("ui.move", args);
    }
    ImGui::SameLine();
    if (view.button("Delete", "delete", !root)) view.run("ui.remove");
}

void files(const PanelView& view) {
    auto& doc = view.doc;
    const auto& current = doc.files().reference;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##document", current.empty() ? "Open a project .rml" : current.c_str())) {
        for (const auto& [id, record] : view.session.context().assets().records()) {
            if (record.path.extension() != ".rml") continue;
            if (ImGui::Selectable(record.virtualPath.c_str(), current == record.virtualPath))
                view.run("ui.open", {{"document", record.virtualPath}});
        }
        ImGui::EndCombo();
    }
    if (view.button("File...", "file")) ImGui::OpenPopup("UI file");
    if (ImGui::BeginPopup("UI file")) {
        ImGui::TextUnformatted("Project path");
        ImGui::InputText("##path", doc.pathInput.data(), doc.pathInput.size());
        if (view.button("Open", "open") && view.run("ui.open", {{"document", doc.pathInput.data()}}))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (view.button("New", "new") && view.run("ui.open", {{"document", doc.pathInput.data()}, {"create", true}}))
            ImGui::CloseCurrentPopup();
        if (!current.empty() && view.button("Discard changes and reload", "discard") &&
            view.run("ui.open", {{"document", current}, {"discard", true}})) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!doc.model()) return;
    ImGui::SameLine();
    if (view.button(doc.dirty() ? "Save *" : "Save", "save", doc.dirty())) view.run("ui.save");
    ImGui::SameLine();
    if (view.button("Undo", "undo", view.session.context().canUndo())) view.run("history.undo");
    ImGui::SameLine();
    if (view.button("Redo", "redo", view.session.context().canRedo())) view.run("history.redo");
}
} // namespace

void hierarchy(const PanelView& view) {
    files(view);
    if (!view.doc.model()) return;
    actions(view);
    ImGui::Separator();
    const auto model = view.doc.model(); // Keep ranges alive when a drop publishes a replacement.
    ui::ChildScope area("elements", {}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    if (area) tree(view, *model, model->root());
}

void drawPalette(const PanelView& view) {
    const auto model = view.doc.model();
    if (!model) { ImGui::TextWrapped("Open or create a document in UI Hierarchy."); return; }
    auto parent = view.doc.selection();
    if (!model->at(parent).container()) parent = model->at(parent).parent;
    ImGui::TextDisabled("Insert into  %s  %s", model->at(parent).tag.c_str(), model->at(parent).get("id").c_str());
    const auto width = ImGui::GetContentRegionAvail().x;
    const auto columns = std::clamp(static_cast<int>(width / (118 * view.ui.dpi)), 1, 7);
    if (ImGui::BeginTable("components", columns)) {
        for (const auto& item : palette()) {
            ImGui::TableNextColumn();
            if (view.button(item.title, std::string("add.") + item.kind, true, {-1, 34 * view.ui.dpi}))
                view.run("ui.insert", {{"kind", item.kind}, {"parent", parent}});
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("AZURE_UI_COMPONENT", item.kind, std::char_traits<char>::length(item.kind) + 1);
                ImGui::TextUnformatted(item.title);
                ImGui::EndDragDropSource();
            }
        }
        ImGui::EndTable();
    }
    mockPanel(view);
}
} // namespace azurerender::ui_editor
