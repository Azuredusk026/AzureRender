#include "NarrativePlugin.hpp"
#include "NarrativeDocument.hpp"
#include "AuthoringBindings.hpp"
#include "authoring/StoryDiagnostics.hpp"
#include "authoring/StoryOperations.hpp"
#include "authoring/StoryAssets.hpp"
#include "panels/LayeredPreviewControls.hpp"
#include "panels/NarrativeWorkspace.hpp"
#include "preview/DirectorPreview.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "editor/plugins/EditorPreview.hpp"

namespace azurerender::narrative {
namespace {
class ViewSource final : public ILayeredViewSource, public ISceneViewSource {
public:
    explicit ViewSource(EditorSession& session) : session_(session) {}
    std::shared_ptr<const Layered2DScene> bind(const std::filesystem::path& path) override {
        return source(session_).bindView(path);
    }
    LayeredViewSample sample() const override {
        const auto& preview = sequence(session_);
        return {preview.frame(), preview.cursor().seconds};
    }
    SceneViewSample sceneSample() const override { return sequence(session_).sceneFrame(); }
    void reused() noexcept override { source(session_).noteBindingReuse(); }
private:
    EditorSession& session_;
};

class NarrativePlugin final : public IEditorPlugin {
public:
    explicit NarrativePlugin(std::shared_ptr<const AuthoringBindings> catalog) : catalog_(std::move(catalog)) {}
    void install(EditorPluginContext& ctx) override {
        if (!ctx.config.empty()) throw std::invalid_argument("Unknown narrative plugin configuration");
        story::registerAssets(ctx);
        registerDirectorPreview(ctx);
        ctx.registerDirtyDocument<Document>([catalog=catalog_](EditorContext& context, EditService& edits) {
            return std::make_shared<Document>(context, edits, catalog);
        });
        ctx.diagnostics.add("narrative", [catalog=catalog_,&session=ctx.session](const EditorContext& context) {
            auto& active = source(session);
            active.synchronize();
            const auto* working = !active.asset().empty() && active.dirty() ? &active.editing() : nullptr;
            return story::checkSources(context,*catalog,active.asset(),working);
        });
        using Json = nlohmann::json;
        ctx.commands.add({"story.check", 1, {{"type","object"},{"properties",Json::object()},
                                              {"required",Json::array()}}, false, false, false},
            [check=ctx.diagnostics.at("narrative")](EditorContext& context, const Json&) {
                return check(context);
            });
        registerStoryOperations(ctx.commands, ctx.session);
        registerSequenceOperations(ctx.commands, ctx.session);
        source_ = std::make_unique<ViewSource>(ctx.session);
        ctx.services.provide<ILayeredViewSource>(*source_);
        ctx.services.provide<ISceneViewSource>(*source_);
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
        ctx.views.observations.add("storySource", [&session=ctx.session] { return source(session).status(); });
        ctx.views.observations.add("storyTimeline", [this] { return panel_->timelineObservation(); });
        ctx.views.observations.add("storyGraph", [this] { return panel_->graphObservation(); });
        ctx.views.previews.add("narrative", [this] { return panel_->uiPreview(); });
    }
    void shutdown() noexcept override {
        panel_ = nullptr;
        source_.reset();
    }
private:
    std::shared_ptr<const AuthoringBindings> catalog_;
    NarrativeWorkspace* panel_ = nullptr;
    std::unique_ptr<ViewSource> source_;
};
}

void registerPlugin(EditorPluginRegistry& registry) {
    registerPlugin(registry,standardStageViews());
}

void registerPlugin(EditorPluginRegistry& registry, EditorStageBindings bindings) {
    registerPlugin(registry,AuthoringBindings{std::move(bindings),{}});
}

void registerPlugin(EditorPluginRegistry& registry, AuthoringBindings bindings) {
    auto catalog = std::make_shared<const AuthoringBindings>(std::move(bindings));
    registry.registerFactory({"narrative", 1, {"editor.panel", "editor.document", "editor.diagnostic"}, {}},
        [catalog] { return std::make_unique<NarrativePlugin>(catalog); });
}
} // namespace azurerender::narrative
