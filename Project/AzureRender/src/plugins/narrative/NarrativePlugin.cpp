#include "NarrativePlugin.hpp"
#include "NarrativeDocument.hpp"
#include "authoring/StoryDiagnostics.hpp"
#include "authoring/StoryOperations.hpp"
#include "panels/LayeredPreviewControls.hpp"
#include "panels/NarrativeWorkspace.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "editor/plugins/EditorPreview.hpp"

namespace azurerender::narrative {
namespace {
class ViewSource final : public ILayeredViewSource {
public:
    explicit ViewSource(EditorSession& session) : session_(session) {}
    std::shared_ptr<const Layered2DScene> bind(const std::filesystem::path& path) override {
        return source(session_).bindView(path);
    }
    LayeredViewSample sample() const override {
        const auto& preview = sequence(session_);
        return {preview.frame(), preview.cursor().seconds};
    }
    void reused() noexcept override { source(session_).noteBindingReuse(); }
private:
    EditorSession& session_;
};

class NarrativePlugin final : public IEditorPlugin {
public:
    void install(EditorPluginContext& ctx) override {
        if (!ctx.config.empty()) throw std::invalid_argument("Unknown narrative plugin configuration");
        ctx.documents.add<Document>([](EditorContext& context, EditService& edits) {
            return std::make_shared<Document>(context, edits);
        });
        ctx.diagnostics.add("narrative", story::checkSources);
        registerStoryOperations(ctx.commands, ctx.session);
        registerSequenceOperations(ctx.commands, ctx.session);
        source_ = std::make_unique<ViewSource>(ctx.session);
        ctx.services.provide<ILayeredViewSource>(*source_);
        ctx.views.workbench.add("narrative", [&session=ctx.session](const EditorPanelUi& ui) {
            drawSequence(session, ui);
        });
        ctx.views.renderInspector.add("narrative", [&session=ctx.session](const auto& observe) {
            drawLayeredPreviewControls(session, observe);
        });
        ctx.panels.registerFactory({"panel.story-writing",1,{"editor.panel"},{}}, [this,&session=ctx.session] {
            auto panel = std::make_unique<NarrativeWorkspace>(session);
            panel_ = panel.get();
            return panel;
        });
        ctx.overlays.addCanvas("narrative", [this](const EditorViewportCanvas& canvas) { panel_->drawCanvas(canvas); });
        ctx.views.endFrame.add("narrative", [this] { panel_->endFrame(); });
        ctx.views.observations.add("storyTimeline", [this] { return panel_->timelineObservation(); });
        ctx.views.previews.add("narrative", [this] { return panel_->uiPreview(); });
    }
    void shutdown() noexcept override {
        panel_ = nullptr;
        source_.reset();
    }
private:
    NarrativeWorkspace* panel_ = nullptr;
    std::unique_ptr<ViewSource> source_;
};
}

void registerPlugin(EditorPluginRegistry& registry) {
    registry.registerFactory({"narrative", 1, {"editor.panel", "editor.document", "editor.diagnostic"}, {}},
        [] { return std::make_unique<NarrativePlugin>(); });
}
} // namespace azurerender::narrative
