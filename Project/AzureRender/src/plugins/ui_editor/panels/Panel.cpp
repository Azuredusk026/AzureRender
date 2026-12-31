#include "Panel.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "ui/Containers.hpp"
#include <imgui_internal.h>

namespace azurerender::ui_editor {
namespace {
class Panel final : public IEditorPanel {
public:
    Panel(EditorSession& session, std::string id, std::string title, Draw render)
        : session_(session), id_(std::move(id)), title_(std::move(title)), render_(render) {}
    std::string_view id() const noexcept override { return id_; }
    std::string_view title() const noexcept override { return title_; }
    void draw(PanelContext& context) override {
        const auto label = title_ + "###" + id_;
        const auto dpi = context.ui().dpi;
        ImGui::SetNextWindowSize({330 * dpi, 520 * dpi}, ImGuiCond_FirstUseEver);
        if (first_ && id_ != "ui-palette") {
            const auto* neighbor = ImGui::FindWindowByName(id_ == "ui-hierarchy" ? "###outliner" : "###inspector");
            if (neighbor && neighbor->DockId) ImGui::SetNextWindowDockID(neighbor->DockId, ImGuiCond_Once);
            first_ = false;
        }
        ui::WindowScope window(label.c_str(), session_.workspace().open(id_));
        if (!window) return;
        auto& doc = document(session_);
        if (!doc.error.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 170, 118, 255));
            ImGui::TextWrapped("%s", doc.error.c_str());
            ImGui::PopStyleColor();
        }
        render_({session_, doc, context.ui()});
    }
private:
    EditorSession& session_;
    std::string id_, title_;
    Draw render_;
    bool first_ = true;
};
} // namespace

void registerPanel(EditorPluginContext& ctx, std::string id, std::string title, Draw render) {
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
    const auto click = ImGui::Button(label, size);
    ui.observe("ui." + name);
    ImGui::EndDisabled();
    return click;
}
} // namespace azurerender::ui_editor
