#include "app/EditorFrontend.hpp"
#include "app/AzureRenderApp.hpp"
#include "app/AzureRenderInternal.hpp"
#include "assets/AssetDeformation.hpp"
#include "assets/Scene2D.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/plugins/EditorPreview.hpp"
#include "render/features/layered2d/Layered2D.hpp"
#include "ecs/PostProcessVolume.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "render/features/layered2d/Layered2DPost.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "editor/EditorSession.hpp"
#include "editor/EditorCameraController.hpp"
#include "editor/viewport/EditorCameraService.hpp"
#include "editor/ui/ViewportDesignTokens.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "render/CameraProjection.hpp"
#include <chrono>
#include <ostream>

namespace azurerender {
using namespace internal;
void EditorFrontend::retireFrameViews() {
    app_.pollDevtools();
    if(state_.editorLayer)state_.editorLayer->completePreviewTextures(app_.frameExecution_.completed());
}
void EditorFrontend::applyAllocationPreview(RenderSettings& settings) const {
    if (auto* session = app_.runOptions_.editorSession.get(); session && !session->playing())
        session->workbenchPresets().applyAllocation(settings);
}
void EditorFrontend::synchronizeViewportCamera() {
    state_.frameSamplingPreview.reset();
    if(app_.runOptions_.editorSession && app_.runOptions_.editorSession->editCameraActive()){
        auto& session=*app_.runOptions_.editorSession;session.synchronizeViewportCamera(app_.cameraPosition_,app_.cameraTarget_);
        if (!session.playing()) {
            auto& preview = session.workbenchPresets();
            preview.applyAllocation(app_.effectiveRenderSettings_);
            state_.frameSamplingPreview = preview.sampling();
        }
        if(session.consumeViewportViewChange()){app_.cameraPosition_=session.viewportView().position;app_.cameraTarget_=session.viewportView().target;app_.autoRotate_=false;}
        if(state_.editorCameraFar>0){session.viewportView().nearPlane=state_.editorCameraNear;session.viewportView().farPlane=state_.editorCameraFar;}
        app_.effectiveRenderSettings_.cameraView=session.viewportView();app_.effectiveRenderSettings_.cameraNear=session.viewportView().nearPlane;app_.effectiveRenderSettings_.cameraFar=session.viewportView().farPlane;
    }
}
void EditorFrontend::refreshSceneAssets() {
    if (app_.runOptions_.editorSession != nullptr) {
        auto& session=*app_.runOptions_.editorSession;
        const auto revisionBeforeAssetScan=session.context().revision();
        const auto changedAssets=session.playing()?0:session.context().reloadChangedAssets();
        const bool fullReload=session.consumeAssetReloadRequest();
        if (!session.playing()) {
            if (fullReload || changedAssets)
                app_.requestEditorSceneReload(!fullReload && state_.previewDocumentRevision==revisionBeforeAssetScan);
            if (state_.editorLightRequest) {
                refreshStudioLight();
                // Reuse the viewport's transient progress label for slow reads.
                const bool waiting = state_.editorLightRequest && std::chrono::steady_clock::now() -
                    state_.editorLightRequest->started > std::chrono::milliseconds(180);
                if (state_.editorLayer) state_.editorLayer->setSceneResourcesPending(waiting);
            }
            if (!state_.editorLightRequest) app_.advanceEditorSceneReload();
        } else if (fullReload || changedAssets) {
            if(changedAssets)session.context().log("Asset reload requested; changed files: "+std::to_string(changedAssets));
            app_.invalidatePreviews(!fullReload && state_.previewDocumentRevision==revisionBeforeAssetScan);
            app_.rebuildEditorSceneRenderer();
        }
        std::string captureLabel;
        if (!state_.editorSceneReload && !state_.editorReloadQueued && session.consumeCaptureRequest(captureLabel)) {
            app_.captureReplay_.request(std::move(captureLabel));
        }
    }
}
void EditorFrontend::drawPanels(unsigned imageIndex) {
    if (state_.editorLayer != nullptr) {
        state_.editorLayer->setViewportImageIndex(imageIndex);
        state_.editorLayer->setPreviewSubmission(app_.frameExecution_.nextSubmission());
        state_.editorLayer->setCameraState(app_.cameraPosition_,app_.cameraTarget_);
        const auto view=azurerender::characterView(app_.effectiveRenderSettings_,app_.cameraPosition_,app_.cameraTarget_);
        const auto projection=azurerender::characterProjection(app_.effectiveRenderSettings_,static_cast<float>(app_.renderExtent_.width)/app_.renderExtent_.height);
        app_.runOptions_.editorSession->context().setViewportCameraMatrices(view,projection);
        app_.runOptions_.editorSession->context().setDebugProjection(multiply(projection,view));
        state_.editorLayer->newFrame(app_.captureReplay_.fixedStep() ? app_.captureReplay_.step():0.F);
        const auto* renderState=app_.sceneRenderer_?app_.sceneRenderer_->sceneState():nullptr;
        state_.editorLayer->setRenderProgress(renderState?renderState->accumulatedSamples:0,renderState?renderState->targetSamples:0);
        state_.editorLayer->drawPanels();
        azurerender::EditorViewportInput viewportInput =
            state_.editorLayer->consumeViewportInput();
        auto& session=*app_.runOptions_.editorSession;
        if(session.editCameraActive() && session.consumeViewportViewChange()){app_.cameraPosition_=session.viewportView().position;app_.cameraTarget_=session.viewportView().target;app_.autoRotate_=false;}
        if(session.consumeFrameSelection() && session.editCameraActive()) {
            const auto description=session.context().scene().renderDescription();
            const auto* rendererState=app_.sceneRenderer_?app_.sceneRenderer_->sceneState():nullptr;
            const auto bounds=azurerender::SelectionBounds::resolve(description,session.selection().selected(),[&](const std::string& resource)->std::optional<azurerender::scene::AxisAlignedBounds>{
                if(rendererState)for(const auto& entry:rendererState->pickables) {
                    const auto node=std::find_if(description.nodes.begin(),description.nodes.end(),[&](const auto& n){return n.id==entry.node;});
                    if(node!=description.nodes.end() && node->resourceId==resource && entry.asset)return azurerender::scene::AxisAlignedBounds{entry.asset->boundsMin,entry.asset->boundsMax};
                }
                return {};
            });
            if(bounds.valid){
                const float radius=.5F*vectorLength(subtract(bounds.bounds.maximum,bounds.bounds.minimum));
                state_.editorCameraNear=std::max(.00001F,std::min(app_.effectiveRenderSettings_.cameraNear,radius*.001F));
                state_.editorCameraFar=std::max(app_.effectiveRenderSettings_.cameraFar,radius*100.F);
                app_.effectiveRenderSettings_.cameraNear=state_.editorCameraNear;app_.effectiveRenderSettings_.cameraFar=state_.editorCameraFar;
            }
            auto& editorView=session.viewportView();editorView.nearPlane=app_.effectiveRenderSettings_.cameraNear;editorView.farPlane=app_.effectiveRenderSettings_.cameraFar;
            const auto framed=azurerender::EditorCameraService::frameSelection(editorView,bounds,static_cast<float>(app_.renderExtent_.width)/app_.renderExtent_.height);
            if(framed.passed){app_.cameraPosition_=framed.position;app_.cameraTarget_=framed.target;app_.autoRotate_=false;}
            else session.log("ERROR: "+framed.diagnostic);
        }
        if (session.editCameraActive() && azurerender::EditorCameraController::apply(viewportInput,session.viewportView())) {
            app_.cameraPosition_=session.viewportView().position;app_.cameraTarget_=session.viewportView().target;
            app_.autoRotate_ = false;
        }
        if(session.editCameraActive()){session.synchronizeViewportCamera(app_.cameraPosition_,app_.cameraTarget_);app_.effectiveRenderSettings_.cameraView=session.viewportView();}
        state_.editorLayer->setCameraState(app_.cameraPosition_,app_.cameraTarget_);
        if (viewportInput.pickRequested) {
            app_.pendingPickRequested_ = true;
            app_.pendingPickAdditive_ = viewportInput.pickAdditive;
            app_.pendingPickX_ = viewportInput.pickX;
            app_.pendingPickY_ = viewportInput.pickY;
        }
        std::uint32_t viewportWidth = 0;
        std::uint32_t viewportHeight = 0;
        if (state_.editorLayer->consumeViewportResizeRequest(
                viewportWidth, viewportHeight)) {
            app_.requestedEditorViewportExtent_ = {
                viewportWidth,
                viewportHeight,
            };
            app_.editorViewportResizeRequested_ = true;
        }
    }
}
void EditorFrontend::applyViewportDiagnostic() {
    updateGraphCapture();
    app_.previewBloomOnly_ = false;
    auto* document = app_.runOptions_.editorSession.get();
    if (!document || document->playing() || !document->context().isProject()) {
        app_.layeredPreview_.reset();
        app_.layeredPreviewSample_.reset();
        app_.layeredPreviewSeconds_.reset();
        if (!layeredDocument_.empty()) previewVolumes_.clear();
        layeredDocument_.clear();
    } else {
        const auto& editor = document->context();
        if (layeredDocument_ != editor.documentId() || layeredRevision_ != editor.revision() ||
            layeredAssets_ != editor.assetBindingVersion()) {
            std::filesystem::path path;
            ecs::World volumes;
            for (const auto& node : editor.scene().nodes) {
                using Volume = ecs::PostProcessVolumeComponent;
                const auto data = editor.componentData(node.id, Volume::kTypeId);
                if (data.is_object()) {
                    const auto entity = volumes.createEntity();
                    const auto& registry = runtimeComponentRegistry();
                    registry.install(Volume::kTypeId, volumes, entity,
                        {{"type", Volume::kTypeId}, {"version", Volume::kVersion}, {"data", data}});
                    for (const auto& [id, rule] : registry.volumeRules()) {
                        const auto fields = editor.componentData(node.id, id);
                        if (!fields.is_object()) continue;
                        registry.install(id, volumes, entity,
                            {{"type", id}, {"version", registry.metadata().type(id).version}, {"data", fields}});
                    }
                }
                if (!path.empty()) continue;
                const auto ui = editor.componentData(node.id, "azure.game-ui");
                if (!ui.is_object() || !ui.value("enabled", true) || ui.value("asset", "").empty()) continue;
                path = editor.assets().resolveReference(ui.at("asset").get<std::string>());
            }
            previewVolumes_.swap(volumes);
            auto* provider = document->plugins().service<ILayeredViewSource>();
            std::shared_ptr<const Layered2DScene> layers;
            if (provider) layers = provider->bind(path);
            else if (path.extension() == ".azure2d") {
                if (path == app_.layeredPreviewPath_ && layeredDocument_ == editor.documentId() &&
                    layeredAssets_ == editor.assetBindingVersion()) layers = app_.layeredPreview_;
                else layers = Scene2D::load(path).layers();
            }
            if (layers != app_.layeredPreview_) {
                if (path == app_.layeredPreviewPath_ && layeredDocument_ == editor.documentId() &&
                    layeredAssets_ == editor.assetBindingVersion() && app_.renderPipeline_->screenStatus().layers &&
                    app_.renderPipeline_->screenStatus().layers->updateParameters(app_.layeredPreview_, layers))
                    if (provider) provider->reused();
                app_.layeredPreview_ = std::move(layers);
                app_.layeredPreviewPath_ = path;
                app_.layeredPreviewSample_.reset();
            }
            layeredDocument_ = editor.documentId();
            layeredRevision_ = editor.revision();
            layeredAssets_ = editor.assetBindingVersion();
        }
    }
    if(auto* session=app_.runOptions_.editorSession.get();session && !session->playing()){
        auto& settings = app_.effectiveRenderSettings_;
        auto& preview = session->workbenchPresets();
        const auto sampling = state_.frameSamplingPreview.value_or(settings.antiAliasing);
        // Commands issued during UI drawing take structural effect at the next
        // allocation boundary. Only publish a pipeline after its load succeeds.
        const auto& loaded = state_.editorRenderResources.pipeline();
        if (settings.pipeline != loaded) settings.pipeline = loaded;
        if (const auto* source = session->plugins().service<ISceneViewSource>()) {
            if (const auto camera = source->sceneSample().camera) {
                settings.cameraView = *camera;
                settings.cameraNear = camera->nearPlane;
                settings.cameraFar = camera->farPlane;
            }
        }
        auto* provider = session->plugins().service<ILayeredViewSource>();
        const auto sample = provider && app_.layeredPreview_ ? provider->sample() : LayeredViewSample{};
        app_.layeredPreviewSample_ = sample.frame;
        app_.layeredPreviewSeconds_.reset();
        if (app_.layeredPreviewSample_) app_.layeredPreviewSeconds_ = sample.seconds;
        const float scatter = app_.renderPipeline_->screenStatus().scatter();
        ecs::applyActivePostProcessVolume(previewVolumes_, settings,
            app_.layeredPreviewSeconds_.value_or(app_.postProcessSeconds_), scatter,
            settings.cameraView ? settings.cameraView->position : app_.cameraPosition_);
        session->study().apply(settings, app_.localReadReport_, preview.renderPath(), preview.localLightStrength());
        if (app_.layeredPreviewSample_)
            applyLayered2DPost(*app_.layeredPreviewSample_, settings);
        preview.previewFrame(settings, scatter);
        app_.previewBloomOnly_ = preview.postView() == "bloom";
        if (settings.pipeline != loaded) settings.pipeline = loaded;
        // Keep the old HDR and its lighting paired until the replacement is resident.
        state_.editorRenderResources.applyResidentSky(settings.sky);
        settings.antiAliasing = sampling;
        if(const auto mode=session->viewportDiagnosticMode()){
            app_.effectiveRenderSettings_.diagnosticView=*mode;
        }
    }
}
void EditorFrontend::cancelFrameViews() {
        if(state_.renderViews)state_.renderViews->cancel(app_.frameExecution_.nextSubmission());
}
void EditorFrontend::submitFrameViews() {
    if(state_.renderViews)state_.renderViews->submitted(app_.frameExecution_.submitted());
}
VkExtent2D EditorFrontend::fixedViewportExtent() const {
    const auto* session=app_.runOptions_.editorSession.get();
    if(!session || session->playing() || !session->study().active()) return {};
    return {session->study().renderWidth(),session->study().renderHeight()};
}
bool EditorFrontend::readyForViewportResize() const {
    return !state_.editorSceneReload;
}
void EditorFrontend::updateGizmoScreenData() {

    if (app_.runOptions_.editorSession == nullptr) {
        return;
    }
    auto& editorContext = app_.runOptions_.editorSession->context();
    editorContext.setDebugProjection(multiply(azurerender::characterProjection(app_.effectiveRenderSettings_,
        static_cast<float>(app_.renderExtent_.width)/app_.renderExtent_.height),azurerender::characterView(app_.effectiveRenderSettings_,app_.cameraPosition_,app_.cameraTarget_)));
    editorContext.setViewportCameraMatrices(azurerender::characterView(app_.effectiveRenderSettings_,app_.cameraPosition_,app_.cameraTarget_),
        azurerender::characterProjection(app_.effectiveRenderSettings_,static_cast<float>(app_.renderExtent_.width)/app_.renderExtent_.height));
    editorContext.syncComponents();
    if (!app_.ecsRenderableLogged_) {
        azurerender::RuntimeDiagnostics::instance().print(
            "ecs",
            "ECS visible renderables: "
                + std::to_string(editorContext.visibleRenderableCount()));
        app_.ecsRenderableLogged_ = true;
    }
    editorContext.setGizmoScreen({});
    editorContext.setPickTargets({});
    const azurerender::RendererSceneState* sceneState =
        app_.sceneRenderer_ != nullptr ? app_.sceneRenderer_->sceneState() : nullptr;
    if (sceneState == nullptr || sceneState->asset == nullptr
        || sceneState->modelMatrix == nullptr) {
        return;
    }
    const LoadedAsset& asset = *sceneState->asset;
    std::map<std::string,azurerender::scene::AxisAlignedBounds> assetBounds;
    std::map<std::string,std::array<float,3>> pickTargets;
    for(const auto& entry:sceneState->pickables)if(entry.asset) {
        const auto& mesh=*entry.asset;
        const auto node=std::find_if(editorContext.scene().nodes.begin(),editorContext.scene().nodes.end(),[&](const auto& value){return value.id==entry.node;});
        if(node!=editorContext.scene().nodes.end())assetBounds[node->resourceId]={mesh.boundsMin,mesh.boundsMax};
        const Vector3 center={(mesh.boundsMin[0]+mesh.boundsMax[0])*.5F,(mesh.boundsMin[1]+mesh.boundsMax[1])*.5F,(mesh.boundsMin[2]+mesh.boundsMax[2])*.5F};
        pickTargets[entry.node]=transformPosition(entry.model,center);
    }
    editorContext.setPickTargets(std::move(pickTargets));
    editorContext.setSelectionAssetBounds(std::move(assetBounds));
    if (!editorContext.isProject() && (app_.selectedPrimitiveIndex_ < 0
        || static_cast<std::size_t>(app_.selectedPrimitiveIndex_)
            >= asset.primitives.size())) {
        return;
    }
    Matrix4 currentModel{};
    std::memcpy(currentModel.data(), sceneState->modelMatrix, sizeof(Matrix4));
    const float aspect =
        static_cast<float>(app_.renderExtent_.width)
        / static_cast<float>(app_.renderExtent_.height);
    const Matrix4 view = azurerender::characterView(app_.effectiveRenderSettings_,app_.cameraPosition_,app_.cameraTarget_);
    const Matrix4 projection =
        azurerender::characterProjection(app_.effectiveRenderSettings_,aspect);
    const Matrix4 viewProj = multiply(projection, view);
    const std::array<float, 3>& translation =
        editorContext.gizmoTranslation();
    Vector3 gizmoCenter=translation;
    if(editorContext.isProject()) {
        if(!editorContext.selectedNode())return;
        const auto description=editorContext.scene().renderDescription();
        const auto transforms=azurerender::scene::resolveNodeWorldTransforms(description);
        gizmoCenter=transformPosition(transforms.at(editorContext.selectedNodeIndex()),{0,0,0});
    } else {
        const auto center=transformPosition(currentModel,asset.primitives[app_.selectedPrimitiveIndex_].center);
        for(unsigned axis=0;axis<3;++axis)gizmoCenter[axis]+=center[axis];
    }
    const auto projectToScreen = [&viewProj](const Vector3& world) {
        const float clipX = viewProj[0] * world[0]
            + viewProj[4] * world[1]
            + viewProj[8] * world[2]
            + viewProj[12];
        const float clipY = viewProj[1] * world[0]
            + viewProj[5] * world[1]
            + viewProj[9] * world[2]
            + viewProj[13];
        const float clipW = viewProj[3] * world[0]
            + viewProj[7] * world[1]
            + viewProj[11] * world[2]
            + viewProj[15];
        if (std::abs(clipW) < 1.0e-6F) {
            return std::array<float, 2>{0.0F, 0.0F};
        }
        return std::array<float, 2>{clipX / clipW, clipY / clipW};
    };
    const std::array<float, 2> centerNdc = projectToScreen(gizmoCenter);
    if (centerNdc[0] < -1.2F || centerNdc[0] > 1.2F
        || centerNdc[1] < -1.2F || centerNdc[1] > 1.2F) {
        return;
    }
    constexpr float kAxisLen = 0.3F;
    const std::array<float, 2> endX =
        projectToScreen({gizmoCenter[0] + kAxisLen, gizmoCenter[1], gizmoCenter[2]});
    const std::array<float, 2> endY =
        projectToScreen({gizmoCenter[0], gizmoCenter[1] + kAxisLen, gizmoCenter[2]});
    const std::array<float, 2> endZ =
        projectToScreen({gizmoCenter[0], gizmoCenter[1], gizmoCenter[2] + kAxisLen});
    azurerender::EditorContext::GizmoScreenData data{};
    data.valid = true;
    const auto screen=azurerender::EditorWorkspace::ndcToScreen(centerNdc[0],centerNdc[1]);
    data.centerX=screen[0];data.centerY=screen[1];
    const auto projectedAxis=[](float x,float y){return std::array<float,2>{x,y};};
    const std::array<float, 2> axisXScreen = projectedAxis(
        (endX[0] - centerNdc[0]) * 0.5F,
        (endX[1] - centerNdc[1]) * 0.5F);
    const std::array<float, 2> axisYScreen = projectedAxis(
        (endY[0] - centerNdc[0]) * 0.5F,
        (endY[1] - centerNdc[1]) * 0.5F);
    const std::array<float, 2> axisZScreen = projectedAxis(
        (endZ[0] - centerNdc[0]) * 0.5F,
        (endZ[1] - centerNdc[1]) * 0.5F);
    data.axisXScreenX = axisXScreen[0];
    data.axisXScreenY = axisXScreen[1];
    data.axisYScreenX = axisYScreen[0];
    data.axisYScreenY = axisYScreen[1];
    data.axisZScreenX = axisZScreen[0];
    data.axisZScreenY = axisZScreen[1];
    data.pixelToWorld = 0.005F;
    editorContext.setGizmoScreen(data);

}
bool EditorFrontend::pickProjectNode(const RendererSceneState* sceneState,const CameraPickRay& ray) {
    if (auto* session = app_.runOptions_.editorSession.get(); session && session->context().isProject()) {
        std::string selected;
        if (sceneState && !sceneState->pickables.empty()) {
            float bestDistance = std::numeric_limits<float>::max();
            for (const auto& entry : sceneState->pickables) {
                const auto& mesh = *entry.asset;
                for (std::size_t index = 0; index + 2 < mesh.indices.size(); index += 3) {
                    const auto a = transformPosition(entry.model, azurerender::deformedVertexPosition(mesh, mesh.indices[index], entry.pose, entry.morph));
                    const auto b = transformPosition(entry.model, azurerender::deformedVertexPosition(mesh, mesh.indices[index + 1], entry.pose, entry.morph));
                    const auto c = transformPosition(entry.model, azurerender::deformedVertexPosition(mesh, mesh.indices[index + 2], entry.pose, entry.morph));
                    const float distance = rayTriangleDistance(ray.origin, ray.direction, a, b, c);
                    if (distance > 0 && distance < bestDistance) {
                        bestDistance = distance;
                        selected = entry.node;
                    }
                }
            }
        }
        if (session->references().active()) {
            if (!selected.empty()) {
                session->edit("reference.deliver", {{"kind", "node"}, {"id", selected}});
            }
        } else {
            session->edit("selection.click", {{"id", selected}, {"ctrl", app_.pendingPickAdditive_}});
        }
        return true;
    }
    return false;
}
void EditorFrontend::appendHud(std::ostream& text) const {
    if (app_.runOptions_.editorMode) {
        const azurerender::EditorContext& editorContext =
            app_.runOptions_.editorSession->context();
        const azurerender::SceneDocument& editorScene = editorContext.scene();
        text << "EDITOR PREVIEW V1 | VIEWPORT: LIVE VULKAN\n"
             << "SCENE OUTLINER: ";
        if (editorScene.nodes.empty()) {
            text << "<EMPTY>";
        } else {
            for (std::size_t index = 0;
                 index < editorScene.nodes.size(); ++index) {
                if (index > 0) text << " | ";
                text << (index == editorContext.selectedNodeIndex()
                             ? "*" : " ")
                     << printableHudText(editorScene.nodes[index].name, 20);
            }
        }
        text << "\nINSPECTOR: OUTLINE " << app_.effectiveRenderSettings_.outline.strength
             << "  EXPOSURE " << app_.effectiveRenderSettings_.grade.exposureEv
             << "  PRESET " << app_.effectiveRenderSettings_.showcasePreset << '\n'
             << "ASSET BROWSER: ";
        if (editorScene.resources.empty()) {
            text << "<EMPTY>";
        } else {
            for (std::size_t index = 0;
                 index < editorScene.resources.size(); ++index) {
                if (index > 0) text << " | ";
                text << printableHudText(
                    editorScene.resources[index].path.u8string(), 38);
            }
        }
        text << "\nCONSOLE: [/] OUTLINE  -/= EXPOSURE  F1-F3 LIGHT  CLOSE=SAVES\n";
    }
}
void EditorFrontend::configureGrid(GroundGridUniform& grid) const {
    // The display pass blends the ground grid after grading. A sampled 2D
    // canvas has no world plane. Preserve the user's policy for the level pose.
    if (app_.layeredPreviewSample_ && app_.effectiveRenderSettings_.layered.view != 6) return;
    if(app_.editorUiEnabled_ && app_.runOptions_.editorSession && app_.runOptions_.editorSession->editCameraActive()){
        auto& session=*app_.runOptions_.editorSession;
        const auto policy=session.viewportOverlayPolicies().find("grid");
        if(policy!=session.viewportOverlayPolicies().end() && policy->second=="all"){
            const auto& view=session.viewportView();
            grid.viewProjection=azurerender::internal::multiply(azurerender::cameraProjectionMatrix(view,
                static_cast<float>(app_.renderExtent_.width)/app_.renderExtent_.height),azurerender::cameraViewMatrix(view));
            grid.minor=azurerender::ui::ViewportDesignTokens::minorGrid;grid.major=azurerender::ui::ViewportDesignTokens::majorGrid;
            grid.xAxis=azurerender::ui::ViewportDesignTokens::xAxis;grid.zAxis=azurerender::ui::ViewportDesignTokens::zAxis;
            grid.options={1,1,20,0};
        }
    }
}
void EditorFrontend::scheduleFrameViews(RenderGraph& graph,const SceneFrameData& frame,const RenderContext& sceneContext) {
    // All views consume the same snapshot after the host advances simulation.
    if(state_.renderViews)state_.renderViews->schedule(graph,frame,sceneContext,app_.frameExecution_.nextSubmission());
}
void EditorFrontend::recordInterface(VkCommandBuffer commandBuffer,unsigned imageIndex) {
    if (app_.editorUiEnabled_ && state_.editorLayer != nullptr) {
        VkClearValue editorClear{};
        editorClear.color.float32[0] = 0.035F;
        editorClear.color.float32[1] = 0.040F;
        editorClear.color.float32[2] = 0.050F;
        editorClear.color.float32[3] = 1.0F;
        VkRenderPassBeginInfo editorPassInfo{
            VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        editorPassInfo.renderPass = app_.editorUiRenderPass_;
        editorPassInfo.framebuffer = app_.editorUiFramebuffers_[imageIndex];
        editorPassInfo.renderArea.extent = app_.gpu_.output().extent;
        editorPassInfo.clearValueCount = 1;
        editorPassInfo.pClearValues = &editorClear;
        vkCmdBeginRenderPass(
            commandBuffer, &editorPassInfo, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport editorViewport{};
        editorViewport.width = static_cast<float>(app_.gpu_.output().extent.width);
        editorViewport.height = static_cast<float>(app_.gpu_.output().extent.height);
        editorViewport.maxDepth = 1.0F;
        VkRect2D editorScissor{};
        editorScissor.extent = app_.gpu_.output().extent;
        vkCmdSetViewport(commandBuffer, 0, 1, &editorViewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &editorScissor);
        state_.editorLayer->render(commandBuffer);
        vkCmdEndRenderPass(commandBuffer);
    }
}
void EditorFrontend::setViewCommandBuffer(VkCommandBuffer next) {
            if (state_.renderViews) state_.renderViews->setScheduledCommandBuffer(next);
}
}
