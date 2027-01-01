#include "Panel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Containers.hpp"
#include <algorithm>
#include <string_view>

namespace azurerender::ui_editor {
namespace {
struct Drag { Key key; std::uint64_t generation; };
const char* title(const PaletteItem& item) {
    const std::string_view kind = item.kind;
    if (kind == "div") return caption("Container", "容器");
    if (kind == "text") return caption("Text", "文字");
    if (kind == "image") return caption("Image", "圖片");
    if (kind == "nine-slice") return caption("Nine-Slice", "九宮格");
    if (kind == "button") return caption("Button", "按鈕");
    if (kind == "input") return caption("Input Field", "輸入欄位");
    if (kind == "scroll") return caption("Scroll List", "捲動清單");
    return ui::tr(item.title);
}

Key insertionParent(const PanelView& view) {
    const auto& element = view.doc.model()->at(view.doc.selection());
    return element.container() ? view.doc.selection() : element.parent;
}

void insertItems(const PanelView& view, Key parent, const char* prefix) {
    for (const auto& item : palette()) {
        if (view.menuItem(title(item), std::string(prefix) + item.kind,
                caption("Insert this element in the container.", "將此元素插入容器。")))
            view.run("ui.insert", {{"kind", item.kind}, {"parent", parent}});
    }
}

void duplicateOrDelete(const PanelView& view, const UiDocumentModel& model, Key key, const char* prefix) {
    const auto* reason = key == model.root() ?
        caption("Select an element below the document root.", "請選取文件根節點下的元素。") : nullptr;
    if (view.menuItem(ui::tr("Duplicate"), std::string(prefix) + "duplicate",
                      caption("Duplicate the selected element and its children.", "複製所選元素及其子元素。"), reason))
        view.run("ui.duplicate", {{"key", key}});
    if (view.menuItem(ui::tr("Delete"), std::string(prefix) + "delete",
                      caption("Delete the selected element and its children.", "刪除所選元素及其子元素。"), reason))
        view.run("ui.remove", {{"key", key}});
}

void contextMenu(const PanelView& view, const UiDocumentModel& model, Key key, bool background) {
    const auto parent = background ? model.root() : key;
    const bool container = model.at(parent).container();
    const bool add = ImGui::BeginMenu(caption("Add Child Element", "新增子元素"), container);
    view.ui.observe("ui.context.add");
    hint(container ? caption("Choose a child element to insert.", "選擇要插入的子元素。") :
                     caption("This element cannot contain children.", "此元素無法包含子元素。"));
    if (add) {
        insertItems(view, parent, "context.add.");
        ImGui::EndMenu();
    }
    ImGui::Separator();
    duplicateOrDelete(view, model, key, "context.");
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

} // namespace

void insertElement(const PanelView& view) {
    insertItems(view, insertionParent(view), "insert.");
}

void hierarchyActions(const PanelView& view) {
    const auto model = view.doc.model();
    const auto key = view.doc.selection();
    const auto parent = model->at(key).parent;
    const bool root = key == model->root();
    const auto& siblings = model->at(root ? key : parent).children;
    const auto at = std::find(siblings.begin(), siblings.end(), key);
    const auto index = static_cast<std::size_t>(at - siblings.begin());
    const bool up = !root && index > 0;
    const auto* noUp = up ? nullptr : caption("There is no previous element.", "上方沒有其他同層元素。");
    const auto* noDown = !root && index + 1 < siblings.size() ? nullptr :
        caption("There is no next element.", "下方沒有其他同層元素。");
    const auto* noNest = up && model->at(siblings[index - 1]).container() ? nullptr :
        caption("The previous element must be a container.", "上一個元素必須是容器。");
    const auto* noUnnest = !root && parent != model->root() ? nullptr :
        caption("Select an element inside a nested container.", "請選取巢狀容器中的元素。");
    if (view.menuItem(caption("Move Up", "上移"), "up",
                      caption("Move before the previous element.", "移至上一個元素前方。"), noUp))
        view.run("ui.move", {{"parent", parent}, {"before", siblings[index - 1]}});
    if (view.menuItem(caption("Move Down", "下移"), "down",
                      caption("Move after the next element.", "移至下一個元素後方。"), noDown)) {
        Json args{{"parent", parent}};
        if (index + 2 < siblings.size()) args["before"] = siblings[index + 2];
        view.run("ui.move", args);
    }
    if (view.menuItem(caption("Indent", "增加縮排"), "nest",
                      caption("Move into the previous container.", "移入上一個容器。"), noNest))
        view.run("ui.move", {{"parent", siblings[index - 1]}});
    if (view.menuItem(caption("Outdent", "減少縮排"), "unnest",
                      caption("Move out of the parent container.", "移出父容器。"), noUnnest)) {
        const auto outer = model->at(parent).parent;
        const auto& list = model->at(outer).children;
        const auto after = std::find(list.begin(), list.end(), parent) + 1;
        Json args{{"parent", outer}};
        if (after != list.end()) args["before"] = *after;
        view.run("ui.move", args);
    }
    ImGui::Separator();
    duplicateOrDelete(view, *model, key, "");
}

void hierarchy(const PanelView& view) {
    const auto model = view.doc.model(); // Keep ranges alive when a drop publishes a replacement.
    ui::ChildScope area("elements", {}, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
    if (!area) return;
    tree(view, *model, model->root());
    if (model->at(model->root()).children.empty())
        ImGui::TextWrapped("%s", caption("Choose + Element or right-click to add a child.", "按「+ 元素」或按右鍵新增子元素。"));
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
    const auto parent = insertionParent(view);
    ImGui::TextDisabled(caption("Insert into  %s  %s", "插入至  %s  %s"), model->at(parent).tag.c_str(), model->at(parent).get("id").c_str());
    const auto width = ImGui::GetContentRegionAvail().x;
    const auto columns = std::clamp(static_cast<int>(width / (118 * view.ui.dpi)), 1, 7);
    if (ImGui::BeginTable("components", columns)) {
        for (const auto& item : palette()) {
            ImGui::TableNextColumn();
            if (view.button(title(item), std::string("add.") + item.kind,
                    caption("Click to insert or drag to a container.", "按一下插入，或拖曳到容器。"),
                    nullptr, {-1, 30 * view.ui.dpi}))
                view.run("ui.insert", {{"kind", item.kind}, {"parent", parent}});
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload("AZURE_UI_COMPONENT", item.kind, std::char_traits<char>::length(item.kind) + 1);
                ImGui::TextUnformatted(title(item));
                ImGui::EndDragDropSource();
            }
        }
        ImGui::EndTable();
    }
    mockPanel(view);
}
} // namespace azurerender::ui_editor
