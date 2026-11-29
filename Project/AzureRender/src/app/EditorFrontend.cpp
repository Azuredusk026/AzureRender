#include "app/EditorHostState.hpp"
#include "app/ApplicationFrontend.hpp"
#include "app/AzureRenderApp.hpp"
#include "app/AzureRenderInternal.hpp"
#include "assets/AssetDeformation.hpp"
#include "editor/EditorSession.hpp"
#include "editor/EditorWorkspace.hpp"
#include "editor/EditorAutomation.hpp"
#include "editor/ImGuiEditorLayer.hpp"
#include "extensions/ISceneRenderer.hpp"
#include "scenes/BuiltinRendererCatalog.hpp"
#ifdef AZURERENDER_HAS_IMGUI
#include <imgui_impl_glfw.h>
#endif
namespace azurerender {
using namespace internal;
class EditorFrontend final : public ApplicationFrontend {
public:
    explicit EditorFrontend(AzureRenderApp& app):app_(app){app_.editorState_=&state_;}
    RuntimeServices runtimeServices(EngineKernel& kernel) override {
        auto* session=app_.runOptions_.editorSession.get();
        if(!session)return kernel.services();
        auto* levels=session->levels();
        return {session->runtime(),session->game(),session->scripts(),session->presentation(),levels?&levels->assets():nullptr};
    }
    SettingRegistry* settingsRegistry() override {
        auto* session=app_.runOptions_.editorSession.get();
        return session?&session->settings():nullptr;
    }
    std::string userSettingsPath(std::string path) override {
        if(auto* session=app_.runOptions_.editorSession.get()){
            if(path.empty())path=(EditorWorkspace::configDirectory()/"settings.json").u8string();
            session->setUserSettingsPath(std::filesystem::u8path(path));
        }
        return path;
    }
    void settingsStarted() override;
    bool needsObservations() const override {return state_.editorAutomation && state_.editorAutomation->needsObservations();}
    std::optional<std::size_t> observedNodeCount() const override {
        if(auto* session=app_.runOptions_.editorSession.get())return session->viewScene().nodes.size();
        return std::nullopt;
    }
    bool acceptsEditorEvents() const override {return bool(state_.editorLayer);}
    void queueEditorEvent(const nlohmann::json& event) override {
        if(!state_.editorLayer)throw std::logic_error("Editor input requires an editor host");
        state_.editorLayer->queueInputEvent(event);
    }
    void registerObservations(ObservationRegistry&,ValidationCallbacks&) override;
    void validationReady() override {
        if(state_.editorAutomation)state_.editorAutomation->setObservations([this](const auto& name){
            return app_.validation_->observations().query(name);
        });
    }
    void configureAutomation() override {
        const auto& path=app_.runOptions_.editorActionsPath;
        if(!path.empty())state_.editorAutomation=std::make_unique<EditorAutomation>(path);
    }
    bool automationComplete() const override {return !state_.editorAutomation||state_.editorAutomation->complete();}
    bool shouldClose() override {
        auto* session=app_.runOptions_.editorSession.get();
        if(app_.frontend_->shouldClose()){
            if(!session)return true;
            session->edit("document.close");
            if(!session->closeReady())app_.frontend_->cancelCloseRequest();
        }
        return session&&session->closeReady();
    }
    void pollEvents() override {
        app_.frontend_->pollEvents();
        for(auto& drop:app_.frontend_->consumeFileDrops())if(state_.editorLayer)state_.editorLayer->queueFileDrop(std::move(drop));
    }
    void attachSession() override;
    void detachSession() override {
        if(auto* session=app_.runOptions_.editorSession.get())session->context().detachRenderSettings();
    }
    void initializeInterface() override;
    void initializeDeveloperViews() override {app_.initializeDevtools();}
private:
    EditorHostState state_;
    AzureRenderApp& app_;
};
void EditorFrontend::registerObservations(ObservationRegistry& observations,ValidationCallbacks& callbacks){
    observations.add("developer.status",[this]{return ObservationValue(app_.previewOperation("developer.describe",{}).dump());});
    observations.add("developer.shaderState",[this]{return ObservationValue(app_.previewOperation("developer.describe",{}).at("shaderState").get<std::string>());});
    observations.add("developer.shaderGeneration",[this]{return ObservationValue(static_cast<std::int64_t>(app_.previewOperation("developer.describe",{}).at("shaderGeneration").get<std::uint64_t>()));});
    if(auto session=app_.runOptions_.editorSession) {
        observations.add("document.id",[session]{return ObservationValue(session->edits().version().documentId);});
        observations.add("document.revision",[session]{return ObservationValue(static_cast<std::int64_t>(session->edits().version().revision));});
        observations.add("document.contentHash",[session]{return ObservationValue(session->edits().version().contentHash);});
        observations.add("document.version",[session]{return ObservationValue(session->edits().version().describe().dump());});
        observations.add("selection.id",[session]{const auto* node=session->context().selectedNode();return ObservationValue(node?node->id:std::string());});
        observations.add("editor.workspace",[this]{return ObservationValue(state_.editorLayer?state_.editorLayer->workspaceSnapshot(false).dump():std::string("{}"));});
        observations.add("editor.dirty",[session]{return ObservationValue(session->context().dirty());});
        observations.add("editor.playing",[session]{return ObservationValue(session->playing());});
        observations.add("editor.building",[session]{return ObservationValue(session->building());});
        observations.add("ai.state",[session]{return ObservationValue(session->proposalReport().at("state").get<std::string>());});
        observations.add("ai.available",[session]{return ObservationValue(session->modelAvailable());});
        observations.add("ai.proposal",[session]{return ObservationValue(session->proposalReport().dump());});
        callbacks.describe=[session](const auto&){return session->edits().describe();};
        callbacks.edit=[session](const nlohmann::json& request) {
            const auto& version=request.at("baseVersion");
            EditRequest edit{request.at("requestId").get<std::string>(),request.at("commandId").get<std::string>(),request.value("parameters",nlohmann::json::object()),
                {version.at("documentId").get<std::string>(),version.at("revision").get<std::uint64_t>(),version.at("contentHash").get<std::string>()},request.value("mergeKey",std::string())};
            const auto result=session->editRequest(edit);
            if(!result)throw std::runtime_error(result.diagnostics.dump());
            return nlohmann::json{{"version",result.version.describe()},{"diff",result.diff},{"value",result.value}};
        };
    }
}
void EditorFrontend::settingsStarted(){
    if(app_.runOptions_.editorSession&&app_.engineSettings_->get("ai.enabled").get<bool>()){
        ModelProcessOptions process;
        process.executable=std::filesystem::u8path(app_.runOptions_.aiPython);
        const auto tool=ResourceLocator().publicAsset("test_model.gltf").parent_path().parent_path()/"tools/ai_bridge.py";
        process.arguments={tool.u8string()};
        if(!app_.runOptions_.aiConfig.empty()){process.arguments.push_back("--config");process.arguments.push_back(std::filesystem::absolute(std::filesystem::u8path(app_.runOptions_.aiConfig)).u8string());}
        if(!app_.runOptions_.aiFixture.empty()){process.arguments.push_back("--fixture");process.arguments.push_back(std::filesystem::absolute(std::filesystem::u8path(app_.runOptions_.aiFixture)).u8string());}
        process.workingDirectory=tool.parent_path();
        app_.runOptions_.editorSession->configureModel(std::make_shared<ModelProcess>(std::move(process)));
    }
}
void EditorFrontend::attachSession() {
    if (app_.runOptions_.editorSession != nullptr) {
        app_.runOptions_.editorSession->context().attachRenderSettings(app_.renderSettings_);
        app_.runOptions_.editorSession->setPlacementRaycast([this](const auto& origin,const auto& direction)->std::optional<std::array<float,3>> {
            const auto* state=app_.sceneRenderer_?app_.sceneRenderer_->sceneState():nullptr;
            if(!state)return {};float nearest=std::numeric_limits<float>::max();
            for(const auto& entry:state->pickables) {
                const auto& mesh=*entry.asset;
                for(std::size_t i=0;i+2<mesh.indices.size();i+=3){
                    const auto a=transformPosition(entry.model,azurerender::deformedVertexPosition(mesh,mesh.indices[i],entry.pose,entry.morph));
                    const auto b=transformPosition(entry.model,azurerender::deformedVertexPosition(mesh,mesh.indices[i+1],entry.pose,entry.morph));
                    const auto c=transformPosition(entry.model,azurerender::deformedVertexPosition(mesh,mesh.indices[i+2],entry.pose,entry.morph));
                    const auto distance=rayTriangleDistance(origin,direction,a,b,c);if(distance>0&&distance<nearest)nearest=distance;
                }
            }
            if(nearest==std::numeric_limits<float>::max())return {};
            return addVectors(origin,scaleVector(direction,nearest));
        });
    }
}

void EditorFrontend::initializeInterface() {
    if (!app_.editorUiEnabled_) {
        return;
    }
    if (state_.editorLayer == nullptr) {
        auto& context=app_.runOptions_.editorSession->context();
        if(context.isProject())for(std::size_t i=0;i<context.scene().nodes.size();++i) {
            const auto data=context.componentData(context.scene().nodes[i].id,"azure.character");
            if(!data.is_null()&&data.value("controlled",true)) {
                app_.runOptions_.editorSession->edit("node.select",{{"index",i}});
                app_.runOptions_.editorSession->edit("viewport.frame-selection");break;
            }
        }
        state_.editorLayer = std::make_unique<azurerender::ImGuiEditorLayer>(app_.runOptions_.editorSession);
        std::vector<std::string> features;
        for (const auto& entry : azurerender::BuiltinRendererCatalog::createFeatureRegistry().descriptors())
            features.push_back(entry.id);
        state_.editorLayer->setRenderCatalog(azurerender::BuiltinRendererCatalog::pipelineDefaults(), std::move(features));
    }
    state_.editorLayer->initialize(
        app_.frontend_->nativeHandle(),
        app_.instance_,
        app_.physicalDevice_,
        app_.device_,
        app_.graphicsQueueFamily_,
        app_.graphicsQueue_,
        app_.editorUiRenderPass_,
        static_cast<std::uint32_t>(app_.swapchainImages_.size()),app_.swapchainFormat_);
#if defined(AZURERENDER_HAS_IMGUI)
    // The backend normally forwards each key to both the game and ImGui.
    // Give focused game navigation one recipient while preserving editor key releases.
    glfwSetKeyCallback(app_.frontend_->nativeHandle(), [](GLFWwindow* window, int key, int scan, int action, int mods) {
        const auto* app = static_cast<AzureRenderApp*>(glfwGetWindowUserPointer(window));
        constexpr int editorShortcutModifiers = GLFW_MOD_CONTROL | GLFW_MOD_ALT | GLFW_MOD_SUPER;
        if (app && app->editorState_->editorLayer && app->gameUi_
            && (app->editorState_->editorLayer->acceptsGameInput()
                || (app->editorState_->editorLayer->acceptsViewportShortcuts() && app->gameUi_->wantsKeyboard()))
            && (mods & editorShortcutModifiers) == 0 && action != GLFW_RELEASE
            && app->gameUi_->wantsNavigationKey(key)) {
            AzureRenderApp::keyCallback(window, key, scan, action, mods);
            return;
        }
        ImGui_ImplGlfw_KeyCallback(window, key, scan, action, mods);
    });
#endif
    state_.editorLayer->setViewportImages(
        app_.editorViewportSampler_,
        app_.editorViewportImageViews_,
        app_.renderExtent_.width,
        app_.renderExtent_.height);
}
std::unique_ptr<ApplicationFrontend> makeApplicationFrontend(AzureRenderApp& app){
    return std::make_unique<EditorFrontend>(app);
}
}
