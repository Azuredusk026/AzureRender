#include "Panel.hpp"
#include "editor/EditorSession.hpp"
#include <algorithm>
#include <cmath>
#include <imgui_internal.h>

namespace azurerender::ui_editor {
namespace {
void documents(const PanelView& view) {
    ImGui::SetNextWindowSizeConstraints({240 * view.ui.dpi, 0}, {530 * view.ui.dpi, 390 * view.ui.dpi});
    if (!ImGui::BeginPopup("##documents")) return;
    ImGui::TextUnformatted(caption("Open UI Document", "開啟 UI 文件"));
    if (ImGui::IsWindowAppearing()) {
        view.filter.Clear();
        ImGui::SetKeyboardFocusHere();
    }
    ui::searchField("##filter", caption("Search project files", "搜尋專案檔案"), view.filter, 290 * view.ui.dpi);
    std::vector<std::string> choices;
    auto& session = view.session;
    const auto* editor = session.assetEditors().forComponent("azure.game-ui");
    for (const auto& [id, record] : session.context().assets().records())
        if (session.assetEditors().find("ui", record.virtualPath) == editor &&
            view.filter.PassFilter(record.virtualPath.c_str()))
            choices.push_back(record.virtualPath);
    std::sort(choices.begin(), choices.end());
    if (choices.empty()) ImGui::TextDisabled("%s", caption("No matching UI Documents.", "找不到相符的 UI 文件。"));
    for (const auto& path : choices) {
        const bool open = ImGui::Selectable(path.c_str(), view.doc.files().reference == path);
        view.ui.observe("ui.document." + path);
        hint(path.c_str());
        if (open) view.run("ui.open", {{"asset", path}});
    }
    ImGui::EndPopup();
}

void bindingBar(const PanelView& view) {
    const auto& binding = view.doc.binding();
    const auto action = ui::assetBindingBar({binding.document, binding.name, view.doc.dirty(), [&] {
        view.run("reference.reveal", {{"kind", "node"}, {"id", binding.node}});
    }});
    view.ui.observe("ui.save");
    if (action == ui::AssetBindingAction::Ping) {
        if (binding.asset.empty())
            view.doc.error = caption("Save the UI Document before locating it in the Project.",
                                     "請先儲存 UI 文件，再到專案中定位。");
        else view.run("reference.reveal", {{"kind", "asset"}, {"id", binding.asset}});
    }
    if (action == ui::AssetBindingAction::Save) view.run("ui.save");
}

// The shared card owns both buttons. Use its final child layout for the actual
// hit targets, including stacked buttons on narrow docks.
void observeCard(const PanelView& view, const std::string& id, const ui::EmptyStateCardSpec& card) {
    const auto& children = ImGui::GetCurrentWindow()->DC.ChildWindows;
    if (!view.ui.observeRect || children.empty()) return;
    const auto* child = children.back();
    const auto& dc = child->DC;
    const auto end = dc.CursorPosPrevLine;
    const auto dpi = ImGui::GetStyle().FontScaleDpi;
    const auto space = child->WorkRect.GetWidth();
    const auto gap = ImGui::GetStyle().ItemSpacing;
    const auto height = std::max(22 * dpi, ImGui::GetFrameHeight());
    const auto first = std::min(space, ui::buttonWidth(card.primary.c_str()) + 12 * dpi);
    const auto second = std::min(space, ui::buttonWidth(card.secondary.c_str()) + 12 * dpi);
    const bool stack = first + second + gap.x > space;
    const auto x = stack ? dc.CursorStartPos.x + std::floor((space - first) * .5F) : end.x - second - gap.x - first;
    view.ui.observeRect(id + ".create", {x, stack ? end.y - height - gap.y : end.y, first, height});
    view.ui.observeRect(id + ".open", {end.x - second, end.y, second, height});
}

void empty(const PanelView& view, const std::string& panel, bool canAttach, bool canOpen) {
    const auto& c = view.session.context();
    const auto* selected = c.selectedNodes().size() == 1 ? c.selectedNode() : nullptr;
    const auto fields = selected ? c.componentData(selected->id, "azure.game-ui") : Json{};
    const bool useSelection = selected && (fields.is_null() || fields.value("asset", "").empty());
    const auto* detail = useSelection ?
        caption("Create a UI Document on the selected GameObject or open an existing file.",
                "在所選遊戲物件上建立 UI 文件，或開啟現有檔案。") :
        caption("Create a UI Document on a new GameObject or open an existing file.",
                "在新遊戲物件上建立 UI 文件，或開啟現有檔案。");
    ui::EmptyStateCardSpec card{ui::tr("UI Builder"), detail,
        caption("Create UI Document & Attach", "建立並附加 UI 文件"), caption("Open Existing…", "開啟現有文件…"),
        !canAttach, !canOpen};
    card.primaryTooltip = canAttach ? detail : caption("Open a project scene in Edit mode first.", "請先在編輯模式開啟專案場景。");
    card.secondaryTooltip = canOpen ? caption("Browse UI Documents in this project.", "瀏覽此專案的 UI 文件。") :
                                      caption("Open a project in Edit mode first.", "請先在編輯模式開啟專案。");
    const auto pos = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
    if (ui::buttonWidth(card.primary.c_str()) + 56 * view.ui.dpi > size.x)
        card.primary = caption("Create & Attach", "建立並附加");
    const auto id = panel == "ui-hierarchy" ? "ui.empty" : "ui.empty." + panel;
    if (view.ui.observeRect) view.ui.observeRect(id, {pos.x, pos.y, size.x, size.y});
    const auto action = ui::emptyStateCard(card);
    observeCard(view, id, card);
    if (action == ui::EmptyStateAction::Primary)
        view.run("ui.create-and-attach", useSelection ? Json{{"node", selected->id}} : Json::object());
    if (action == ui::EmptyStateAction::Secondary) ImGui::OpenPopup("##documents");
    documents(view);
}

void tools(const PanelView& view, bool canAttach) {
    const auto& c = view.session.context();
    const auto& binding = view.doc.binding();
    const bool unbound = binding.node.empty() && !binding.asset.empty();
    const auto* node = unbound && c.selectedNodes().size() == 1 ? c.selectedNode() : nullptr;
    const auto data = node ? c.componentData(node->id, "azure.game-ui") : Json{};
    const bool selected = node && (data.is_null() || data.value("asset", "").empty());
    const auto* attach = selected ? caption("Attach to Selected Object", "附加至所選物件") :
                                    caption("Attach to New GameObject", "附加至新遊戲物件");
    const auto* unavailable = canAttach ? nullptr : caption("Open a project scene in Edit mode first.", "請先在編輯模式開啟專案場景。");
    const auto* dirty = view.doc.dirty() ? caption("Save or revert your changes first.", "請先儲存或還原變更。") : nullptr;
    const auto* addLabel = caption("+ Element", "+ 元素");
    const auto* addTip = caption("Insert an element in the selected container.", "在所選容器中插入元素。");
    const auto* undoTip = caption("Undo the last edit.", "復原上次編輯。");
    const auto* redoTip = caption("Redo the last undone edit.", "重做上次復原的編輯。");
    const auto* noUndo = c.canUndo() ? nullptr : caption("Nothing to undo.", "沒有可復原的操作。");
    const auto* noRedo = c.canRedo() ? nullptr : caption("Nothing to redo.", "沒有可重做的操作。");

    bool open = false, add = false, create = false, revert = false, attachNow = false, undo = false, redo = false;
    if (ui::beginToolbarStrip("##builder-tools")) {
        const auto start = ImGui::GetCursorScreenPos();
        const auto overflowX = start.x + ImGui::GetContentRegionAvail().x - 1.2F * ImGui::GetFrameHeight();
        const auto gap = ImGui::GetStyle().ItemSpacing.x;
        float room = overflowX - start.x;
        bool placed = false;
        const auto fits = [&](const char* label) { return room >= ui::buttonWidth(label) + gap; };
        const auto tool = [&](const char* label, const char* id, const char* tip, const char* reason = nullptr) {
            if (placed) ImGui::SameLine();
            placed = true;
            room -= ui::buttonWidth(label) + gap;
            return view.button(label, id, tip, reason, {}, ui::ButtonVariant::Toolbar);
        };
        const bool showAdd = fits(addLabel);
        if (showAdd) add = tool(addLabel, "insert", addTip);
        const auto* attachLabel = caption("Attach", "附加");
        const bool showAttach = unbound && fits(attachLabel);
        if (showAttach) attachNow = tool(attachLabel, "attach", attach, unavailable);
        const bool history = room >= ui::buttonWidth(ui::tr("Undo")) + ui::buttonWidth(ui::tr("Redo")) + 3 * gap + 1;
        if (history) {
            if (placed) ui::toolbarSeparator();
            undo = view.button(ui::tr("Undo"), "undo", undoTip, noUndo, {}, ui::ButtonVariant::Toolbar);
            ImGui::SameLine();
            redo = view.button(ui::tr("Redo"), "redo", redoTip, noRedo, {}, ui::ButtonVariant::Toolbar);
        }
        if (placed || history) ImGui::SameLine();
        ImGui::SetCursorScreenPos({std::max(start.x, overflowX), start.y});
        ui::toolbarOverflowMenu("##more", [&] {
            ImGui::SeparatorText(caption("Document", "文件"));
            open = view.menuItem(caption("Open UI Document…", "開啟 UI 文件…"), "open",
                caption("Browse UI Documents in this project.", "瀏覽此專案的 UI 文件。"), dirty);
            create = view.menuItem(caption("Create UI Document & Attach", "建立並附加 UI 文件"), "new",
                caption("Create and attach a new document in this scene.", "在此場景建立並附加新文件。"),
                dirty ? dirty : unavailable);
            if (unbound && !showAttach) attachNow = view.menuItem(attach, "attach", attach, unavailable);
            revert = view.menuItem(caption("Revert…", "還原…"), "revert",
                caption("Discard unsaved changes and reload this file.", "捨棄未儲存的變更並重新載入此檔案。"),
                dirty ? nullptr : caption("No unsaved changes.", "沒有未儲存的變更。"));
            if (!history) {
                ImGui::Separator();
                undo = view.menuItem(ui::tr("Undo"), "undo", undoTip, noUndo);
                redo = view.menuItem(ui::tr("Redo"), "redo", redoTip, noRedo);
            }
            ImGui::SeparatorText(ui::tr("Hierarchy"));
            if (!showAdd) add = view.menuItem(addLabel, "insert", addTip);
            hierarchyActions(view);

            // Keep tall menus on screen after their contents have been measured.
            const auto* popupWork = ImGui::GetWindowViewport();
            const auto popupPos = ImGui::GetWindowPos();
            const float limitY = popupWork->WorkPos.y + std::max(0.F, popupWork->WorkSize.y - ImGui::GetWindowHeight());
            const float popupY = std::clamp(popupPos.y, popupWork->WorkPos.y, limitY);
            if (popupY != popupPos.y) ImGui::SetWindowPos({popupPos.x, popupY});
        }, caption("Document and hierarchy actions", "文件和階層操作"));
        view.ui.observe("ui.overflow");
    }
    ui::endToolbarStrip();
    view.ui.observe("ui.toolbar");

    // Open sibling popups only after the toolbar's ID scope and menu have closed.
    if (undo) view.run("history.undo");
    if (redo) view.run("history.redo");
    if (create) view.run("ui.create-and-attach");
    if (attachNow) {
        Json args{{"asset", binding.asset}};
        if (selected) args["node"] = node->id;
        if (view.run("ui.attach", args)) view.session.selection().requestReveal();
    }
    if (open) ImGui::OpenPopup("##documents");
    documents(view);
    if (add) ImGui::OpenPopup("##insert");
    if (ImGui::BeginPopup("##insert")) {
        insertElement(view);
        ImGui::EndPopup();
    }
    if (revert) ImGui::OpenPopup("##revert");
    if (ImGui::BeginPopup("##revert")) {
        ImGui::TextUnformatted(caption("Discard all unsaved changes to this document?", "捨棄此文件未儲存的變更？"));
        if (view.button(caption("Revert", "還原"), "discard", caption("Reload the saved document.", "重新載入已儲存的文件。"),
                        nullptr, {}, ui::ButtonVariant::Danger) &&
            view.run("ui.open", {{"document", view.doc.files().reference}, {"discard", true}}))
            ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (view.button(ui::tr("Cancel"), "cancel", caption("Keep editing this document.", "繼續編輯此文件。")))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}
} // namespace

void builder(const PanelView& view, const std::string& panel) {
    const auto& c = view.session.context();
    const bool busy = view.session.playing() || view.session.building() || c.importing() ||
                      view.session.dropImporting() || view.session.reimporting();
    const bool canOpen = c.isProject() && !busy;
    const bool canAttach = canOpen && c.scenePath().extension() == ".azurelevel";
    if (!view.doc.model()) {
        empty(view, panel, canAttach, canOpen);
        return;
    }
    ui::ScopedDisabled locked(busy, caption("Return to Edit mode to edit this UI Document.", "回到編輯模式以編輯此 UI 文件。"));
    bindingBar(view);
    tools(view, canAttach);
}
} // namespace azurerender::ui_editor
