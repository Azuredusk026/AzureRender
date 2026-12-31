#include "app/EditorFrontend.hpp"
#include "app/AzureRenderApp.hpp"
#include "app/AzureRenderInternal.hpp"
#include "editor/EditorSession.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "scenes/BuiltinRendererCatalog.hpp"
using namespace azurerender::internal;

void AzureRenderApp::requestEditorSceneReload(bool retainCompatiblePreviews) {
    // Refresh the views against the changed assets now. Publishing the pending
    // renderer leaves views created during preparation available.
    editorState_->editorReloadQueued=true;
    if (editorState_->editorLightRequest && editorState_->editorLayer)
        editorState_->editorLayer->setSceneResourcesPending(false);
    editorState_->editorLightRequest.reset();
    editorState_->preservingEditorScene=true;
    invalidatePreviews(retainCompatiblePreviews);
}
void AzureRenderApp::discardEditorSceneReload(bool restart) {
    if (editorState_->editorSceneReload) {
        auto& pending=*editorState_->editorSceneReload;
        if (pending.renderer)pending.renderer->onUnload(pending.context);
        editorState_->editorSceneReload.reset();
        editorState_->editorReloadQueued=restart;
    }
    if (!restart)editorState_->editorReloadQueued=false;
    editorState_->editorLightRequest.reset();
    if (editorState_->editorLayer)editorState_->editorLayer->setSceneResourcesPending(false);
}
void AzureRenderApp::rebuildEditorSceneRenderer() {
    vkCheck(vkDeviceWaitIdle(gpu_.info().device), "vkDeviceWaitIdle(asset reload)");
    frameExecution_.retireAll();
    drainGpuTimings();
    releasePreparedRenderer();
    if (editorState_->renderViews)editorState_->renderViews->complete(frameExecution_.completed());
    if (sceneRenderer_) {
        azurerender::RenderContext old;
        buildRenderContext(old,nullptr,nullptr,false);
        sceneRenderer_->onUnload(old);
        sceneRenderer_.reset();
    }
    createSceneRenderer();
    azurerender::RuntimeDiagnostics::instance().info("editor","Renderer resources reloaded");
}
void AzureRenderApp::advanceEditorSceneReload() {
    auto& session=*runOptions_.editorSession;
    if (session.playing())return;
    if (!editorState_->editorSceneReload && editorState_->editorReloadQueued) {
        editorState_->editorReloadQueued=false;
        // These targets have renderer-dependent ownership or history. Their
        // replacement still uses the render-target rebuilding transaction.
        if (sampling_.temporalRequested() || sampling_.multisampleRequested()) {
            rebuildEditorSceneRenderer();
            return;
        }
        auto next=std::make_unique<azurerender::EditorSceneReload>();
        next->settings=effectiveRenderSettings_;
        const auto document=session.viewScene();
        next->settings.sky = document.renderSettings.sky;
        // Explicit asset refreshes can change an on-disk target for the same reference.
        next->resources.load(document, next->settings.pipeline, []{});
        try {
            sceneResourcePaths_.reset();
            buildRenderContext(next->context,&next->settings);
            const auto id=azurerender::BuiltinRendererCatalog::documentRendererId(
                next->settings,!next->context.scene.resources.empty());
            next->renderer=azurerender::BuiltinRendererCatalog::createDocumentPipeline(next->settings,id);
            azurerender::validateSceneRendererCapabilities(next->renderer->capabilities());
        } catch (const std::exception& error) {
            editorState_->rejectedEditorResources=std::move(next->resources);
            session.context().log(std::string("Renderer resource preparation failed: ")+error.what());
            return;
        }
        next->context.backgroundPipelinePreparation=true;
        editorState_->preservingEditorScene=true;
        editorState_->editorSceneReload=std::move(next);
        if (editorState_->editorLayer)editorState_->editorLayer->setSceneResourcesPending(true);
        azurerender::RuntimeDiagnostics::instance().info("editor","Preparing renderer resources");
        return; // Publish the first busy frame before beginning preparation.
    }
    if (!editorState_->editorSceneReload)return;
    auto& pending=*editorState_->editorSceneReload;
    try {
        if (!pending.renderer->prepareLoad(pending.context,3.0))return;
        if (editorState_->editorReloadQueued || pending.resources.needsReload(
                session.context().scene(), session.workbenchPresets().pipeline(session.context().renderSettings()))) {
            discardEditorSceneReload(true);
            return;
        }
        const auto capabilities=pending.renderer->capabilities();
        session.setViewportDiagnosticModes(capabilities.diagnosticViewNames);
        vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(editor resource publication)");
        frameExecution_.retireAll();
        drainGpuTimings();
        releasePreparedRenderer();
        if (editorState_->renderViews)editorState_->renderViews->complete(frameExecution_.completed());
        clearCameraTargets();
        if (sceneRenderer_)sceneRenderer_->onUnload(pending.context);
        sceneRenderer_=std::move(pending.renderer);
        playback_.resetForLoad();
        editorState_->editorRenderResources=std::move(pending.resources);
        editorState_->rejectedEditorResources={};
        editorState_->editorSceneReload.reset();
        editorState_->preservingEditorScene=false;
    } catch (const std::exception& error) {
        editorState_->rejectedEditorResources=std::move(pending.resources);
        const bool restart=editorState_->editorReloadQueued || editorState_->rejectedEditorResources.needsReload(
            session.context().scene(), session.workbenchPresets().pipeline(session.context().renderSettings()));
        discardEditorSceneReload(restart);
        const std::string reason=error.what();
        session.context().log("Renderer resource preparation failed: "+reason);
        azurerender::RuntimeDiagnostics::instance().warning("editor","Renderer resource preparation failed: "+reason);
        return;
    }
    if (editorState_->editorLayer)editorState_->editorLayer->setSceneResourcesPending(false);
    azurerender::RuntimeDiagnostics::instance().info("editor","Renderer resources reloaded");
}
void AzureRenderApp::synchronizeEditorRuntime(){
    if(!runOptions_.editorSession)return;
    auto& session=*runOptions_.editorSession;
    session.pollTasks();
    auto& preview = session.workbenchPresets();
    if (preview.pipelines().empty()) {
        auto& telemetry = session.renderTelemetry();
        // Bind the primary-view attachment contract to diagnostics by name.
        // A renderer which does not advertise a mode gets no preview action.
        telemetry.registerDiagnostic("scene-color", "Beauty");
        telemetry.registerDiagnostic("scene-normal", "World Normal");
        telemetry.registerDiagnostic("shadow-map", "Shadow Map");
        telemetry.registerDiagnostic("scene-depth", "Depth");
        std::vector<std::string> features;
        for (const auto& descriptor : azurerender::BuiltinRendererCatalog::createFeatureRegistry().descriptors())
            features.push_back(descriptor.id);
        preview.setCatalog(azurerender::BuiltinRendererCatalog::pipelineDefaults(), features,
            gpu_.info().localReadEnabled, [](const azurerender::RenderPipelineSelection& selection) {
                const auto candidate = azurerender::BuiltinRendererCatalog::createPipeline(selection);
                azurerender::validateSceneRendererCapabilities(candidate->capabilities());
            });
    }
    if(editorState_->editorAutomation) {
        session.projectView().synchronize(session,gpu_.info().localReadEnabled,static_cast<unsigned>(renderSettings_.renderPath));
        editorState_->editorAutomation->advance(gameplayFrame_,session);
    }
    if (!session.playing() && !editorState_->editorSceneReload && !editorState_->editorReloadQueued) {
        const auto& document=session.context().scene();
        const auto& pipeline = preview.pipeline(session.context().renderSettings());
        if (!editorState_->editorRenderResources.needsReload(document, pipeline)) {
            // Undoing to the resident map permits one fresh attempt on redo.
            if (editorState_->rejectedEditorResources.loadedSky().world.selected())
                editorState_->rejectedEditorResources = {};
        } else if (editorState_->rejectedEditorResources.needsReload(document, pipeline)) {
            if (pipeline != editorState_->editorRenderResources.pipeline() ||
                editorState_->editorRenderResources.worldChanged(document)) {
                requestEditorSceneReload(false);
                if (editorState_->editorRenderResources.onlyStudioLightChanged(document, pipeline))
                    editorState_->editorLightRequest.emplace();
            } else static_cast<void>(session.execute(azurerender::EditorCommand::ReloadAssets));
        }
    }
    session.projectView().synchronize(session,gpu_.info().localReadEnabled,static_cast<unsigned>(renderSettings_.renderPath));
    const bool activation=session.consumeDocumentActivation();
    const bool reset=session.consumeRuntimeReset();
    if(reset && activation && !session.playing() && !editorState_->editorWasPlaying &&
            !editorState_->editorSceneReload && !editorState_->editorReloadQueued && sceneRenderer_ &&
            session.projectView().active() && !preview.active() &&
            !editorState_->editorRenderResources.needsReload(session.context().scene()) &&
            renderSettings_.pipeline==session.context().scene().renderSettings.pipeline &&
            renderSettings_.antiAliasing==session.context().scene().renderSettings.antiAliasing) {
        auto settings=session.context().scene().renderSettings;
        azurerender::RenderContext next;
        sceneResourcePaths_.reset();
        buildRenderContext(next,&settings);
        if(sceneRenderer_->reuseScene(next)) {
            playback_.resetForReuse();
            editorState_->editorDisplayedScene.reset();
            editorState_->preservingEditorScene=false;
            invalidatePreviews();
            renderSettings_=settings;
            session.context().attachRenderSettings(renderSettings_);
            azurerender::RuntimeDiagnostics::instance().info("editor","Compatible document reused material pipelines");
            return;
        }
    }
    if(reset){
        discardEditorSceneReload();
        editorState_->editorDisplayedScene.reset();
        editorState_->preservingEditorScene=false;
        if(session.playing() && !editorState_->editorWasPlaying){editorState_->savedEditorCamera=inspection_.camera.position;editorState_->savedEditorTarget=inspection_.camera.target;}
        if(!session.playing() && editorState_->editorWasPlaying){inspection_.camera.position=editorState_->savedEditorCamera;inspection_.camera.target=editorState_->savedEditorTarget;}
        editorState_->editorWasPlaying=session.playing();gameViewportFocus_=false;gameCursorPrimed_=false;
        frontend_->setCursorCaptured(false);
        vkCheck(vkDeviceWaitIdle(gpu_.info().device),"vkDeviceWaitIdle(editor runtime)");gameUi_.reset();gameUiPath_.clear();
        invalidatePreviews();frameExecution_.retireAll();editorState_->renderViews->complete(frameExecution_.completed());
        drainGpuTimings();
        releasePreparedRenderer();
        azurerender::RenderContext context;buildRenderContext(context);if(sceneRenderer_){sceneRenderer_->onUnload(context);sceneRenderer_.reset();}
        applyProjectReferenceViews(session.referenceViews());
        renderSettings_=session.viewScene().renderSettings;createSceneRenderer();
        if(session.playing()){if(session.levels()){
                rendererResourceKey_=session.levels()->current().resourceKey;
                session.levels()->setPrepareHandler([this](const auto& level){prepareLevelRenderer(level);});
                session.levels()->setPreloadHandler([this](const auto& level){return preloadLevelRenderer(level);});
                session.levels()->setReadinessHandler([this](const auto& level){return (sceneRenderer_ && renderSettings_.pipeline==level.scene.renderSettings.pipeline && sceneRenderer_->name()==azurerender::BuiltinRendererCatalog::documentRendererId(level.scene.renderSettings,!level.scene.resources.empty()) && rendererResourceKey_==level.resourceKey) || (preparedRendererReady_ && preparedRenderSettings_.sceneType==level.scene.renderSettings.sceneType && preparedRenderSettings_.pipeline==level.scene.renderSettings.pipeline && preparedResourceKey_==level.resourceKey);});
            }}
        else session.context().attachRenderSettings(renderSettings_);
    }
    if(!session.playing())session.context().attachRenderSettings(renderSettings_);
}

namespace azurerender {
bool EditorFrontend::hasDocumentSession() const {return bool(app_.runOptions_.editorSession);}
void EditorFrontend::synchronizeRuntime(){app_.synchronizeEditorRuntime();}
void EditorFrontend::invalidateAssetPreviews(){app_.invalidatePreviews();}
GameUiPreview* EditorFrontend::uiPreview(){
    return state_.editorLayer ? state_.editorLayer->uiPreview() : nullptr;
}
void EditorFrontend::bindGameUi(GameUi* ui){if(state_.editorLayer)state_.editorLayer->setGameUi(ui);}
bool EditorFrontend::pollSuspended(){
    if(auto* session=app_.runOptions_.editorSession.get()){
        session->pollTasks();
        return !session->closeReady();
    }
    return true;
}
void EditorFrontend::beforeSurfaceWait(){app_.discardEditorSceneReload(true);}
void EditorFrontend::releaseSurfaceViews(){
    app_.invalidatePreviews();
    if(state_.renderViews)state_.renderViews->complete(app_.frameExecution_.completed());
    if(state_.editorLayer)state_.editorLayer->shutdownVulkan();
}
void EditorFrontend::clearViewportTextures(){if(state_.editorLayer)state_.editorLayer->clearViewportImages();}
void EditorFrontend::bindViewportTextures(){
    if(state_.editorLayer)state_.editorLayer->setViewportImages(app_.editorViewportSampler_,app_.editorViewportImageViews_,
        app_.renderExtent_.width,app_.renderExtent_.height);
}
}
