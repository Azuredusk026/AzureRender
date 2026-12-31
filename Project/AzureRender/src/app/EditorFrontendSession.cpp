#include "editor/plugins/EditorPreview.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "app/EditorFrontend.hpp"
#include "app/AzureRenderApp.hpp"
#include "editor/EditorSession.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "runtime/ProjectReferenceViews.hpp"
#include "render/RenderContext.hpp"
namespace azurerender {
bool EditorFrontend::applyProjectViewConfiguration() {
    if (!app_.runOptions_.editorSession)
        return false;
    app_.applyProjectReferenceViews(app_.runOptions_.editorSession->referenceViews());
    return true;
}
bool EditorFrontend::supportsEditorUi() const {
#ifdef AZURERENDER_HAS_IMGUI
    return true;
#else
    return false;
#endif
}
void EditorFrontend::endSceneChanges() { app_.discardEditorSceneReload(); }
void EditorFrontend::finishDeveloperViews() { app_.finishDevtools(); }
std::optional<SceneDocument> EditorFrontend::viewDocument() const {
    if (auto session = app_.runOptions_.editorSession)
        return session->viewScene();
    return std::nullopt;
}
void EditorFrontend::extendRuntimeReport(nlohmann::json &data) const {
    data["developer"] = state_.devtoolsReport;
    data["editorPlaying"] = app_.runOptions_.editorSession && app_.runOptions_.editorSession->playing();
    if (state_.editorAutomation)
        data.update(state_.editorAutomation->report());
    data["editorPreviewFrames"] = app_.editorPreviewFrames_;
    data["editorDebugLines"] = state_.editorLayer ? state_.editorLayer->debugLineCount() : 0;
    if (state_.editorLayer)
        data["editorWorkspace"] = state_.editorLayer->workspaceSnapshot();
    if (app_.runOptions_.editorSession) {
        if (app_.runOptions_.editorSession->workspace().visible("render-graph"))
            data["renderTelemetry"] = app_.runOptions_.editorSession->renderTelemetry().describe();
        if(app_.runOptions_.editorSession->projectView().enabled()) {
            auto study=app_.runOptions_.editorSession->projectView().describe();
            study["lightingDraws"]=app_.localReadReport_.draws;
            study["recordedFrames"]=app_.localReadReport_.recorded;
            if(app_.runOptions_.gpuTimingEnabled) {
                auto& history=study["retired"];
                history=nlohmann::json::array();
                for(const auto& s:app_.localReadSamples_) {
                    history.push_back({{"serial",s.serial},{"path",unsigned(s.path)},{"width",s.width},
                        {"height",s.height},{"gpuMs",s.hasTimestamp?nlohmann::json(s.gpuMs):nlohmann::json(nullptr)},
                        {"recordingMs",s.cpuMs}});
                }
            }
            data[app_.runOptions_.editorSession->projectView().reportKey()]=std::move(study);
        }
        data["gameBuildPassed"] = app_.runOptions_.editorSession->buildResult().passed;
        data["gameBuildMilliseconds"] = app_.runOptions_.editorSession->buildResult().milliseconds;
    }
}
std::string EditorFrontend::shaderDirectory(std::string fallback) const {
    return state_.activeShaderDirectory.empty() ? fallback : state_.activeShaderDirectory;
}
bool EditorFrontend::loadSceneRenderer(const SceneRendererCapabilities &capabilities,
                                       const RenderContext &context) {
    if (app_.runOptions_.editorSession) {
        if (!app_.runOptions_.editorSession->playing()) {
            app_.runOptions_.editorSession->setViewportDiagnosticModes(capabilities.diagnosticViewNames);
        }
        const auto loadedScene = app_.runOptions_.editorSession->viewScene();
        state_.rejectedEditorResources = {};
        state_.preservingEditorScene = false;
        state_.editorDisplayedScene.reset();
        state_.editorRenderResources.load(loadedScene, context.renderSettings->pipeline,
                                          [&] { app_.sceneRenderer_->onLoad(context); });
        return true;
    }
    return false;
}
scene::SceneDescription EditorFrontend::describeScene(const SceneDocument &document) const {
    const bool editing = app_.runOptions_.editorSession && !app_.runOptions_.editorSession->playing();
    return editing ? azurerender::EditorRenderResourceState::describe(document) : document.renderDescription();
}
bool EditorFrontend::ownsGameInput() const {
    return !app_.runOptions_.editorSession || !app_.runOptions_.editorSession->simulating();
}
void EditorFrontend::resolvePointerFocus(bool &focused, bool &captureRequested) {
    if (state_.editorLayer) {
        focused = focused && state_.editorLayer->acceptsGameInput() &&
                  app_.activeRuntime()->state() == azurerender::RuntimeLifecycle::State::Running;
        captureRequested = state_.editorLayer->requestsGameCapture();
        if (!focused)
            app_.gameViewportFocus_ = false;
    }
}
std::optional<double> EditorFrontend::advanceSession(double delta) {
    if (auto session = app_.runOptions_.editorSession)
        return session->advance(delta, [this] { app_.synchronizeGameUi(); });
    return std::nullopt;
}
bool EditorFrontend::editingCamera() const {
    return app_.runOptions_.editorSession && app_.runOptions_.editorSession->editCameraActive();
}
void EditorFrontend::appendPreviewAnimations(SceneFrameData &frame) {
    if (app_.runOptions_.editorSession && app_.runOptions_.editorSession->editCameraActive()) {
        const auto previews = app_.runOptions_.editorSession->animationFrames();
        frame.animations.insert(frame.animations.end(), previews.begin(), previews.end());
        app_.editorPreviewFrames_ += previews.size();
    }
}
void EditorFrontend::prepareSceneSnapshot(
    SceneFrameData &frame, bool hasGameScene,
    const std::shared_ptr<const scene::SceneDescription> &gameDescription) {
    if (app_.runOptions_.editorSession) {
        if (hasGameScene)
            frame.sceneSnapshot = gameDescription;
        else if (state_.preservingEditorScene && state_.editorDisplayedScene)
            frame.sceneSnapshot = state_.editorDisplayedScene;
        else {
            auto& session = *app_.runOptions_.editorSession;
            const auto* provider = session.playing() ? nullptr : session.plugins().service<ISceneViewSource>();
            const auto sample = provider ? provider->sceneSample() : SceneViewSample{};
            const auto& sceneData = session.playing() ? session.viewScene()
                                    : sample.scene ? *sample.scene : session.context().scene();
            frame.sceneSnapshot = std::make_shared<const scene::SceneDescription>(
                app_.resolveRenderDescription(sceneData));
            state_.editorDisplayedScene = frame.sceneSnapshot;
        }
    }
}
void EditorFrontend::applyViewportCamera() {
    if (app_.runOptions_.editorSession && app_.runOptions_.editorSession->editCameraActive()) {
        auto &session = *app_.runOptions_.editorSession;
        session.synchronizeViewportCamera(app_.inspection_.camera.position, app_.inspection_.camera.target);
        const auto* provider = session.plugins().service<ISceneViewSource>();
        const auto sample = provider ? provider->sceneSample() : SceneViewSample{};
        const auto& camera = sample.camera ? *sample.camera : session.viewportView();
        app_.effectiveRenderSettings_.cameraView = camera;
        app_.effectiveRenderSettings_.cameraNear = camera.nearPlane;
        app_.effectiveRenderSettings_.cameraFar = camera.farPlane;
    }
}
void EditorFrontend::applyGizmoTransform(SceneFrameData &frame) {
    if (app_.runOptions_.editorSession != nullptr) {
        if (app_.runOptions_.editorSession->playing())
            frame.gizmoActive = false;
        const azurerender::EditorContext &editorContext = app_.runOptions_.editorSession->context();
        const std::array<float, 3> translation = editorContext.gizmoTranslation();
        const std::array<float, 3> rotation = editorContext.gizmoRotation();
        const std::array<float, 3> scale = editorContext.gizmoScale();
        frame.gizmoTranslation[0] = translation[0];
        frame.gizmoTranslation[1] = translation[1];
        frame.gizmoTranslation[2] = translation[2];
        frame.gizmoRotation[0] = rotation[0];
        frame.gizmoRotation[1] = rotation[1];
        frame.gizmoRotation[2] = rotation[2];
        frame.gizmoScale[0] = scale[0];
        frame.gizmoScale[1] = scale[1];
        frame.gizmoScale[2] = scale[2];
    }
}
void EditorFrontend::stopSessionOperations() {
    if (app_.runOptions_.editorSession)
        app_.runOptions_.editorSession->setPlacementRaycast({});
    if (app_.runOptions_.editorSession && app_.runOptions_.editorSession->playing())
        static_cast<void>(app_.runOptions_.editorSession->execute(azurerender::EditorCommand::Stop));
    if (state_.shaderReloader)
        state_.shaderReloader->cancel();
    app_.discardEditorSceneReload();
}
void EditorFrontend::releaseDeveloperViews() {
    state_.shaderReloader.reset();
    if (app_.runOptions_.editorSession)
        app_.runOptions_.editorSession->setDeveloperServices({});
    state_.thumbnails.reset();
    state_.renderViews.reset();
}
void EditorFrontend::shutdownInterface() {
    if (state_.editorLayer != nullptr) {
        state_.editorLayer->shutdownVulkan();
    }
}
void EditorFrontend::releaseInterface() { state_.editorLayer.reset(); }
bool EditorFrontend::acceptsScroll(bool captured) const {
    return !state_.editorLayer ||
           (captured && state_.editorLayer->acceptsGameInput() && app_.gameViewportFocus_);
}
bool EditorFrontend::acceptsKey(bool gameOwnsInput, bool escape) const {
    return !state_.editorLayer || state_.editorLayer->acceptsViewportShortcuts() ||
           (gameOwnsInput && (escape || state_.editorLayer->acceptsGameInput()));
}
bool EditorFrontend::handleSimulationKey(RuntimeLifecycle *runtime, int key, int action) {
    if (auto session = app_.runOptions_.editorSession; session && session->playing()) {
        if (action == GLFW_PRESS && key == GLFW_KEY_P)
            static_cast<void>(session->execute(runtime->state() == azurerender::RuntimeLifecycle::State::Running
                                                   ? azurerender::EditorCommand::Pause
                                                   : azurerender::EditorCommand::Resume));
        if (action == GLFW_PRESS && key == GLFW_KEY_O &&
            runtime->state() == azurerender::RuntimeLifecycle::State::Paused)
            static_cast<void>(session->execute(azurerender::EditorCommand::Step));
        return true;
    }
    return false;
}
bool EditorFrontend::handleEditorShortcut(int key, int action) {
    if (auto session = app_.runOptions_.editorSession) {
        const auto &settings = session->context().renderSettings();
        if (action == GLFW_PRESS && key == GLFW_KEY_F12) {
            static_cast<void>(session->execute(azurerender::EditorCommand::Capture));
            return true;
        }
        if (action == GLFW_PRESS && key == GLFW_KEY_TAB && session->context().selectedNode()) {
            session->edit("node.select", {{"index", (session->context().selectedNodeIndex() + 1) %
                                                        session->context().scene().nodes.size()}});
            return true;
        }
        if (action == GLFW_PRESS && key >= GLFW_KEY_F1 && key <= GLFW_KEY_F3) {
            session->edit("render.preset", {{"value", key - GLFW_KEY_F1}});
            return true;
        }
        auto values = nlohmann::json::object();
        if (action == GLFW_PRESS) {
            if (key == GLFW_KEY_F9)
                values["stylized"] = !settings.stylizedLightingEnabled;
            if (key == GLFW_KEY_F10)
                values["innerOutline"] = !settings.innerOutlineEnabled;
        }
        if (action == GLFW_PRESS || action == GLFW_REPEAT) {
            if (key == GLFW_KEY_F7)
                values["styleMaskStrength"] = std::max(settings.styleMaskStrength - .1F, 0.F);
            if (key == GLFW_KEY_F8)
                values["styleMaskStrength"] = std::min(settings.styleMaskStrength + .1F, 2.F);
            if (key == GLFW_KEY_F5)
                values["diffuseBandThreshold"] = std::max(settings.diffuseBandThreshold - .05F, .05F);
            if (key == GLFW_KEY_F6)
                values["diffuseBandThreshold"] = std::min(settings.diffuseBandThreshold + .05F, .95F);
            if (key == GLFW_KEY_LEFT_BRACKET)
                values["outline"] = std::max(settings.outline.strength - .05F, 0.F);
            if (key == GLFW_KEY_RIGHT_BRACKET)
                values["outline"] = std::min(settings.outline.strength + .05F, 2.F);
            if (key == GLFW_KEY_MINUS)
                values["exposure"] = std::max(settings.grade.exposureEv - .25F, -8.F);
            if (key == GLFW_KEY_EQUAL)
                values["exposure"] = std::min(settings.grade.exposureEv + .25F, 8.F);
        }
        if (!values.empty()) {
            session->edit("render.settings", {{"values", values}});
            return true;
        }
    }
    if (state_.editorLayer && (key == GLFW_KEY_W || key == GLFW_KEY_E || key == GLFW_KEY_R ||
                               key == GLFW_KEY_Q || key == GLFW_KEY_F || key == GLFW_KEY_0))
        return true;
    return false;
}
} // namespace azurerender
