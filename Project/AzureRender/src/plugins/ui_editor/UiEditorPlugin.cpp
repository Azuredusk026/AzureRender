#include "UiEditorPlugin.hpp"
#include "UiDocument.hpp"
#include "panels/Panel.hpp"
#include "layout/Canvas.hpp"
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
        ctx.registerDirtyDocument<UiDocument>([initial](EditorContext& context, EditService&) {
            return std::make_shared<UiDocument>(context, initial);
        });
        registerEdits(ctx.commands, ctx.session);
        registerAssets(ctx.commands, ctx.session);
        ctx.assets.add(AssetEditorDescriptor{"ui-document", "UI Document", "ui.open",
            "UI Document", "ui.create", {".rml"}, "azure.game-ui", "Open in UI Builder", "ui-hierarchy"});
        ctx.documents.add<Canvas>([](EditorContext&, EditService&) { return std::make_shared<Canvas>(); });
        registerCanvas(ctx.commands, ctx.session);
        registerPanel(ctx, "ui-hierarchy", "UI Builder", hierarchy);
        registerPanel(ctx, "ui-palette", "Palette", drawPalette);
        registerPanel(ctx, "ui-inspector", "UI Inspector", inspector);
        ctx.overlays.addCanvas("ui-editor", [&session = ctx.session](const EditorViewportCanvas& view) {
            canvas(session).draw(session, view);
        });
        ctx.views.endFrame.add("ui-editor", [&session = ctx.session] { canvas(session).endFrame(session); });
        ctx.views.observations.add("uiCanvas", [&session = ctx.session] {
            return canvas(session).describe(document(session), false);
        });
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
