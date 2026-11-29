#include "app/EditorHostState.hpp"
#include "app/ApplicationFrontend.hpp"
#include "app/AzureRenderApp.hpp"
#include "app/AzureRenderInternal.hpp"
#include "assets/AssetDeformation.hpp"
#include "editor/EditorSession.hpp"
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
