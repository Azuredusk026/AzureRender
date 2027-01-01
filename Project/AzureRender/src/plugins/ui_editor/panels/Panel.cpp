#include "Panel.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "ui/Containers.hpp"
#include <algorithm>
#include <cmath>
#include <imgui_internal.h>

namespace azurerender::ui_editor {
namespace {
void fitBuilderDock(ImGuiDockNode* dock, float dpi) {
    // The initial Hierarchy column is sized for names only. Reserve enough
    // space once for the binding bar without taking over the scene viewport.
    if (!dock || !dock->ParentNode || dock->Size.y <= 0) return;
    const auto* split = dock->ParentNode;
    if (split->SplitAxis != ImGuiAxis_X || split->ChildNodes[0] != dock ||
        !split->ChildNodes[1]->HasCentralNodeChild) return;
    const auto size = ImGui::GetMainViewport()->Size;
    const auto initial = EditorWorkspace::layout(size.x, size.y, dpi);
    if (std::abs(dock->Size.x - initial.left) > 2) {
        // After a window resize ImGui keeps both default column widths in
        // pixels. Only grow the original paired split, never a custom ratio.
        const auto* inspector = ImGui::FindWindowByName("###inspector");
        const auto* right = inspector ? inspector->DockNode : nullptr;
        const auto* root = split->ParentNode;
        if (!root || root->SplitAxis != ImGuiAxis_X || !right || root->ChildNodes[1] != right ||
            initial.left <= 0 || std::abs(right->Size.x - dock->Size.x * initial.right / initial.left) > 2)
            return;
    }
    const float width = std::min({440 * dpi, split->Size.x * .38F, split->Size.x - 500 * dpi});
    if (width > dock->Size.x) ImGui::DockBuilderSetNodeSize(dock->ID, {width, dock->Size.y});
}

class Panel final : public IEditorPanel {
public:
    Panel(EditorSession& session, std::string id, std::string title, Draw render)
        : session_(session), id_(std::move(id)), title_(std::move(title)), render_(render) {}
    std::string_view id() const noexcept override { return id_; }
    std::string_view title() const noexcept override { return title_; }
    void draw(PanelContext& context) override {
        const auto label = std::string(ui::tr(title_.c_str())) + "###" + id_;
        const auto dpi = context.ui().dpi;
        ImGui::SetNextWindowSize({330 * dpi, 520 * dpi}, ImGuiCond_FirstUseEver);
        if (first_ && id_ != "ui-palette") {
            const auto* neighbor = ImGui::FindWindowByName(id_ == "ui-hierarchy" ? "###outliner" : "###inspector");
            // Project switches rebuild the workspace but reuse ImGui windows.
            // Move only the initial Scene tab, once per panel instance.
            const auto* previous = ImGui::FindWindowByName(label.c_str());
            const auto* scene = ImGui::FindWindowByName("###viewport");
            if (neighbor && neighbor->DockId &&
                (!previous || (scene && previous->DockId == scene->DockId))) {
                if (id_ == "ui-hierarchy") fitBuilderDock(neighbor->DockNode, dpi);
                ImGui::SetNextWindowDockID(neighbor->DockId);
            }
            first_ = false;
        }
        ui::WindowScope window(label.c_str(), session_.workspace().open(id_));
        if (!window) return;
        auto& doc = document(session_);
        if (!doc.error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 170, 118, 255));
            ImGui::TextWrapped("%s", ui::tr(doc.error.c_str()));
            ImGui::PopStyleColor();
        }
        const PanelView view{session_, doc, context.ui(), filter_};
        const bool empty = !doc.model();
        if (empty || id_ == "ui-hierarchy") builder(view, id_);
        if (!empty) render_(view);
        else if (doc.model() && id_ != "ui-hierarchy") {
            auto& workspace = session_.workspace();
            workspace.setVisible("ui-hierarchy", true);
            workspace.requestPanelFocus("ui-hierarchy");
        }
    }
private:
    EditorSession& session_;
    std::string id_, title_;
    Draw render_;
    ImGuiTextFilter filter_;
    bool first_ = true;
};
} // namespace

void registerPanel(EditorPluginContext& ctx, std::string id, std::string title, Draw render) {
    ctx.setWindowCategory(id, "UI Toolkit");
    ctx.panels.registerFactory({"panel." + id, 1, {"editor.panel"}, {}},
        [&session = ctx.session, id, title, render] { return std::make_unique<Panel>(session, id, title, render); });
}

bool PanelView::run(const std::string& action, Json args, std::string merge) const {
    auto result = session.edit(action, std::move(args), std::move(merge));
    if (result) doc.error.clear();
    else doc.error = result.diagnostics.empty() ? "UI edit failed" :
        result.diagnostics.at(0).value("message", std::string("UI edit rejected"));
    return bool(result);
}
bool PanelView::button(const char* label, const std::string& name, bool enabled, ImVec2 size) const {
    ImGui::BeginDisabled(!enabled);
    const auto click = ImGui::Button(ui::tr(label), size);
    ui.observe("ui." + name);
    ImGui::EndDisabled();
    return click;
}
} // namespace azurerender::ui_editor
