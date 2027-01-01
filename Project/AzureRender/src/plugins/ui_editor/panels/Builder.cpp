#include "Panel.hpp"
#include "editor/EditorSession.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include <algorithm>

namespace azurerender::ui_editor {
namespace {
void documents(const PanelView& view) {
    ImGui::SetNextWindowSizeConstraints({240 * view.ui.dpi, 0}, {530 * view.ui.dpi, 390 * view.ui.dpi});
    if (!ImGui::BeginPopup("##documents")) return;
    if (ImGui::IsWindowAppearing()) {
        view.filter.Clear();
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::TextUnformatted(ui::tr("Open UI Document"));
    ui::searchField("##filter", ui::tr("Search project files"), view.filter, 290 * view.ui.dpi);
    std::vector<std::string> choices;
    auto& session = view.session;
    const auto* editor = session.assetEditors().forComponent("azure.game-ui");
    for (const auto& [id, record] : session.context().assets().records())
        if (session.assetEditors().find("ui", record.virtualPath) == editor &&
            view.filter.PassFilter(record.virtualPath.c_str()))
            choices.push_back(record.virtualPath);
    std::sort(choices.begin(), choices.end());
    if (choices.empty()) ImGui::TextDisabled("%s", ui::tr("No matching .rml files in this project."));
    for (const auto& path : choices) {
        const bool open = ImGui::Selectable(path.c_str(), view.doc.files().reference == path);
        view.ui.observe("ui.document." + path);
        if (open) view.run("ui.open", {{"asset", path}});
    }
    ImGui::EndPopup();
}

void bindingBar(const PanelView& view) {
    const auto& binding = view.doc.binding();
    const float width = ImGui::GetContentRegionAvail().x;
    const auto& path = binding.document;
    const auto fits = [&](const std::string& text) {
        return width >= 190 * view.ui.dpi + 2 * ImGui::CalcTextSize(text.c_str()).x;
    };
    auto label = fits(path) ? path : path.substr(path.rfind('/') + 1);
    const bool compact = !fits(label);
    if (compact) label = view.doc.files().path.stem().u8string();
    const auto action = ui::assetBindingBar({label, binding.name, view.doc.dirty(), [&] {
        view.run("reference.reveal", {{"kind", "node"}, {"id", binding.node}});
    }});
    view.ui.observe("ui.save");
    if (compact) ImGui::TextWrapped("%s%s", path.c_str(), view.doc.dirty() ? " *" : "");
    if (!binding.name.empty() && !fits(binding.name))
        ImGui::TextWrapped(ui::tr("Bound to %s"), binding.name.c_str());
    if (action == ui::AssetBindingAction::Ping) {
        if (binding.asset.empty()) view.doc.error = ui::tr("Save the UI Document before locating it in the Project.");
        else view.run("reference.reveal", {{"kind", "asset"}, {"id", binding.asset}});
    }
    if (action == ui::AssetBindingAction::Save) view.run("ui.save");
}
} // namespace

void builder(const PanelView& view, const std::string& panel) {
    const auto& c = view.session.context();
    const bool project = c.isProject();
    const bool busy = view.session.playing() || view.session.building() || c.importing() ||
                      view.session.dropImporting() || view.session.reimporting();
    const bool canAttach = project && !busy && c.scenePath().extension() == ".azurelevel";
    if (!view.doc.model()) {
        const auto* selected = c.selectedNodes().size() == 1 ? c.selectedNode() : nullptr;
        const auto fields = selected ? c.componentData(selected->id, "azure.game-ui") : Json{};
        const bool useSelection = selected && (fields.is_null() || fields.value("asset", "").empty());
        const auto* detail = useSelection ?
            "Create a UI Document on the selected GameObject or open an existing .rml file." :
            "Create a UI Document on a new GameObject or open an existing .rml file.";
        ui::EmptyStateCardSpec card{ui::tr("UI Builder"), ui::tr(detail),
            ui::tr("Create UI Document & Attach"), ui::tr("Open Existing…"), !canAttach, !project || busy};
        if (ui::buttonWidth(card.primary.c_str()) + 2 * ImGui::GetStyle().WindowPadding.x + 2 >
                ImGui::GetContentRegionAvail().x) {
            card.primaryTooltip = card.primary;
            card.primary = ui::tr("Create & Attach");
        }
        if (!canAttach) card.primaryTooltip = ui::tr("Open a project scene in Edit mode first.");
        if (card.secondaryDisabled) card.secondaryTooltip = ui::tr("Open a project in Edit mode first.");
        const auto pos = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
        if (view.ui.observeRect)
            view.ui.observeRect(panel == "ui-hierarchy" ? "ui.empty" : "ui.empty." + panel,
                                {pos.x, pos.y, size.x, size.y});
        const auto action = ui::emptyStateCard(card);
        if (action == ui::EmptyStateAction::Primary)
            view.run("ui.create-and-attach", useSelection ? Json{{"node", selected->id}} : Json::object());
        if (action == ui::EmptyStateAction::Secondary) ImGui::OpenPopup("##documents");
        documents(view);
        return;
    }

    bindingBar(view);
    ui::ScopedDisabled locked(busy, ui::tr("Return to Edit mode to edit this UI Document."));
    if (view.button("Open Existing…", "open")) ImGui::OpenPopup("##documents");
    documents(view);
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("New")));
    if (view.button("New", "new", canAttach && !view.doc.dirty())) view.run("ui.create-and-attach");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", ui::tr(view.doc.dirty() ? "Save your changes first." : "Create UI Document & Attach"));
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Undo")));
    if (view.button("Undo", "undo", c.canUndo())) view.run("history.undo");
    ui::nextToolbarItem(ui::buttonWidth(ui::tr("Redo")));
    if (view.button("Redo", "redo", c.canRedo())) view.run("history.redo");
    if (view.doc.dirty()) {
        ui::nextToolbarItem(ui::buttonWidth(ui::tr("Revert…")));
        if (view.button("Revert…", "revert")) ImGui::OpenPopup("##revert");
        if (ImGui::BeginPopup("##revert")) {
            if (view.button("Discard changes and reload", "discard") &&
                view.run("ui.open", {{"document", view.doc.files().reference}, {"discard", true}}))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
    const auto& binding = view.doc.binding();
    if (binding.node.empty() && !binding.asset.empty()) {
        const auto* node = c.selectedNodes().size() == 1 ? c.selectedNode() : nullptr;
        const auto data = node ? c.componentData(node->id, "azure.game-ui") : Json{};
        const bool selected = node && (data.is_null() || data.value("asset", "").empty());
        if (view.button(selected ? "Attach to Selected Object" : "Attach to New GameObject", "attach", canAttach)) {
            Json args{{"asset", binding.asset}};
            if (selected) args["node"] = node->id;
            if (view.run("ui.attach", args)) view.session.selection().requestReveal();
        }
    }
}
} // namespace azurerender::ui_editor
