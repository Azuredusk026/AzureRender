#include "UiEditorPlugin.hpp"
#include "UiDocument.hpp"
#include "panels/Panel.hpp"
#include "editor/plugins/EditorPluginContext.hpp"

namespace azurerender::ui_editor {
namespace {
class UiEditorPlugin final : public IEditorPlugin {
public:
    void install(EditorPluginContext& ctx) override {
        for (const auto& item : ctx.config.items())
            if (item.key() != "document" || !item.value().is_string())
                throw std::invalid_argument("Expected ui-editor document path");
        const auto initial = ctx.config.value("document", std::string{});
        ctx.documents.add<UiDocument>([initial](EditorContext& context, EditService&) {
            return std::make_shared<UiDocument>(context, initial);
        });
        registerEdits(ctx.commands, ctx.session);
        registerPanel(ctx, "ui-hierarchy", "UI Hierarchy", hierarchy);
        registerPanel(ctx, "ui-palette", "Palette", drawPalette);
        ctx.views.observations.add("uiEditor", [&session = ctx.session] { return document(session).describe(); });
    }
    void shutdown() noexcept override {}
};
} // namespace

void registerPlugin(EditorPluginRegistry& registry) {
    registry.registerFactory({"ui-editor", 1, {"editor.panel", "editor.document"}, {}},
                             [] { return std::make_unique<UiEditorPlugin>(); });
}
} // namespace azurerender::ui_editor
