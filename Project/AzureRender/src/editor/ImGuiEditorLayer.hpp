#pragma once
#include "editor/console/ConsoleLogModel.hpp"

#include "EditorCameraController.hpp"
#include "EditorSession.hpp"
#include "runtime/GameUi.hpp"
#include "IEditorPanel.hpp"
#include "EditorWorkspace.hpp"
#include "shell/DeveloperToolsPreference.hpp"
#include "panels/SettingsState.hpp"
#include "platform/FileDropEvent.hpp"
#include <deque>

#include <vulkan/vulkan.h>

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include "shell/EditorNotifications.hpp"
#endif

#include <array>
#include <memory>
#include <optional>
#include <vector>
#include <map>
#include <set>

namespace azurerender {

class HostFrontend;
namespace ui { class PreviewImage; }
class GameUiPreview;
class EditorActions;
class StudioLightPicker;

class OutlinerPanel; class InspectorPanel; class AssetBrowserPanel;
class ImGuiEditorLayer final {
public:
    void setRenderCatalog(std::vector<RenderPipelineSelection> pipelines, std::vector<std::string> features) {
        pipelines_ = std::move(pipelines);
        features_ = std::move(features);
    }
    void setRenderProgress(unsigned samples,unsigned target){renderSamples_=samples;renderTargetSamples_=target;}

    explicit ImGuiEditorLayer(std::shared_ptr<EditorSession> session);
    ImGuiEditorLayer(const ImGuiEditorLayer&) = delete;
    ImGuiEditorLayer& operator=(const ImGuiEditorLayer&) = delete;
    ~ImGuiEditorLayer();

    void initialize(
        const HostFrontend& frontend,
        VkInstance instance,
        VkPhysicalDevice physicalDevice,
        VkDevice device,
        std::uint32_t queueFamily,
        VkQueue queue,
        VkRenderPass renderPass,
        std::uint32_t imageCount, VkFormat colorFormat=VK_FORMAT_B8G8R8A8_SRGB);
    void shutdownVulkan();
    void newFrame(float fixedDeltaSeconds=0);
    void drawPanels();
    void completePreviewTextures(std::uint64_t completed);
    void setPreviewSubmission(std::uint64_t submission){previewSubmission_=submission;}
    nlohmann::json workspaceSnapshot(bool includeHistory = true) const;
    void queueInputEvent(nlohmann::json event);
    void queueFileDrop(FileDropEvent event){if(fileDrops_.size()<32)fileDrops_.push_back({std::move(event),session_->context().documentId()});}
    void setCameraState(std::array<float,3> position,std::array<float,3> target){cameraPosition_=position;cameraTarget_=target;}
    void setGameUi(GameUi* ui) { gameUi_=ui; }
    GameUiPreview* uiPreview();
    std::uint64_t debugLineCount() const noexcept { return debugLineCount_; }
    void render(VkCommandBuffer commandBuffer);
    void setViewportImages(
        VkSampler sampler,
        const std::vector<VkImageView>& imageViews,
        std::uint32_t width,
        std::uint32_t height);
    void clearViewportImages();
    void setViewportImageIndex(std::uint32_t imageIndex);
    void setSceneResourcesPending(bool pending) noexcept { sceneResourcesPending_=pending; }
    [[nodiscard]] EditorViewportInput consumeViewportInput() noexcept;
    bool consumeViewportResizeRequest(
        std::uint32_t& width,
        std::uint32_t& height) noexcept;
    [[nodiscard]] bool acceptsViewportShortcuts() const noexcept {
        return viewportAcceptsShortcuts_;
    }
    [[nodiscard]] bool requestsGameCapture() const noexcept { return gameCaptureRequested_; }
    [[nodiscard]] bool acceptsGameInput() const noexcept { return gameInputAllowed_; }

private:
    std::vector<RenderPipelineSelection> pipelines_;
    std::vector<std::string> features_;
    unsigned renderSamples_=0,renderTargetSamples_=0;
    bool sceneResourcesPending_=false;

    struct CapturedFileDrop {FileDropEvent event;std::string document;bool importOnly=false;};
    std::deque<CapturedFileDrop> fileDrops_;
    void processFileDrops();
    struct PreviewTexture {VkDescriptorSet texture=VK_NULL_HANDLE;std::uint64_t lastUse=0;};
    std::map<std::uint64_t,PreviewTexture> previewTextures_;
    std::uint64_t previewSubmission_=0;
    VkDescriptorSet previewTexture(std::uint64_t handle);
    bool cameraPreviewEnabled_=false;
    std::array<char,4096> proposalInstruction_{};
    std::string proposalDomain_="scene",proposalTarget_="document";
    void drawContentAssistancePanel(PanelContext&);
    std::uint64_t proposalSequence_=0;
    void drawSettingsPanel(PanelContext& context);
    void drawProjectBrowserPanel(PanelContext& context);
    void drawEnvironmentPanel(PanelContext& context);
    void drawSceneRendering(PanelContext& context);
    void drawEnvironmentComponents(PanelContext& context);
    void updateProjectWorkspace(bool initial);
    bool projectWorkspace_=false;
    std::filesystem::path layoutDirectory_;
    std::string projectOpenPath_,projectDestination_,projectName_="New Project";
    int projectTemplate_=0;
    nlohmann::json projectRecents_;
    std::filesystem::path recentProject_;

#ifdef AZURERENDER_HAS_IMGUI
    void cancelViewportGizmo();
    bool drawViewportGizmo(ImVec2 origin,ImVec2 size);
    void drawPathInput(const char* label,std::string& value,const std::string& purpose,bool directory,const std::vector<std::string>& extensions={});
#endif
    std::array<float,16> viewportGizmoMatrix_{};
    bool samplingCanvas() const;
    void drawViewportPanel(PanelContext& context);
    void drawTextureAssetPanel();
    void drawAssetTransferPanel();
    void drawMaterialAssetPanel();
    void drawMaterialSlots(const SceneNode&);
    void openMaterialAsset(const std::string& asset);
    void drawPhysicsAuthoring(const SceneNode&);
    void drawDocumentTabs();
    void drawScriptAuthoringPanel(PanelContext&);
    void drawProblemsPanel(PanelContext&);
    void drawPrefabAuthoringPanel(PanelContext&);
    std::string prefabFolder_, prefabName_ = "NewPrefab.azureprefab", prefabOverrideInstance_, prefabFieldScope_;
    std::filesystem::path prefabProject_, scriptProject_;
    std::string prefabDocument_,prefabSelectionNode_;
    std::set<std::string> prefabSelectedFields_;
    std::string scriptTemplateBackend_ = "lua", scriptFolder_, scriptName_ = "NewBehaviour.lua", problemSearch_;
    struct ScriptCreationReceipt {
        std::filesystem::path project;
        std::string asset;
        std::string path;
    };
    std::optional<ScriptCreationReceipt> scriptCreation_;
    std::string displayedDocument_,documentCloseTarget_;
    void drawCapturePanel(PanelContext& context);
    void drawConsolePanel(PanelContext& context);
    void drawBuildPanel(PanelContext& context);
    void drawExampleSelection();
    void drawAnimationPanel(PanelContext& context);
    void drawWorkbenchPresetsPanel();
    void drawRenderGraphPanel();
    void drawGameplayDebugPanel(PanelContext& context);
    void observeWidget(const std::string& id);
    void observeWidget(const std::string& id, const std::array<float, 4>& rect) { widgets_[id] = rect; }
    void injectUiEvents();
    void drawWorkspace();

    std::shared_ptr<EditorSession> session_;
    EditorContext* context_ = nullptr;
    GameUi* gameUi_=nullptr;
    std::vector<std::unique_ptr<IEditorPanel>> panels_;
    OutlinerPanel* outlinerPanel_=nullptr;
    InspectorPanel* inspectorPanel_=nullptr;
    AssetBrowserPanel* assetPanel_=nullptr;
    VkDevice device_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> viewportTextures_;
    std::uint32_t viewportImageIndex_ = 0;
    std::uint32_t viewportWidth_ = 1;
    std::uint32_t viewportHeight_ = 1;
    std::uint32_t resizeCandidateWidth_ = 0;
    std::uint32_t resizeCandidateHeight_ = 0;
    std::uint32_t resizeStableFrames_ = 0;
    bool viewportResizePending_ = false;
    EditorViewportInput viewportInput_;
    std::int32_t gizmoDragAxis_ = -1;
#ifdef AZURERENDER_HAS_IMGUI
    ImVec2 gizmoDragStartMouse_{0.0F, 0.0F};
#endif
    std::array<float, 3> gizmoDragStartTranslation_{0.0F, 0.0F, 0.0F};
    int navigationButton_=-1;
    bool navigationCursorCaptured_=false;
    bool navigationRawMouse_=false;
    std::array<double,2> savedNavigationCursor_{};
    void setNavigationCapture(bool captured);
#ifdef AZURERENDER_HAS_IMGUI
    bool drawViewportOrientation(ImVec2 origin,ImVec2 size);
    void drawViewportOverlays(ImVec2 origin,ImVec2 size);
#endif
    int injectedClickButton_=0;
    std::array<float,3> cameraPosition_{},cameraTarget_{};
    bool viewportGizmoDragActive_ = false;
    std::optional<bool> viewportVisibleBeforePlay_;
    bool viewportFocused_ = false;
    bool viewportAcceptsShortcuts_ = false;
    bool gameCaptureRequested_ = false;
    bool gameInputAllowed_ = false;
    bool initialized_ = false;
    std::uint64_t debugLineCount_ = 0;
    bool dockingLayoutInitialized_ = false;
    bool workspaceRebuildRequested_ = false;
    bool focusDrafts_ = false;
    bool focusAssets_ = false;
    std::string windowTitle_;
    EditorWorkspace& workspace_;
    std::filesystem::path configDirectory_;
    std::string iniPath_;
    std::vector<std::uint32_t> uiFragmentCode_;
    const HostFrontend* frontend_ = nullptr;
    float dpi_ = 1, dpiOverride_ = 0;
    std::uint64_t uiFrame_ = 0;
    nlohmann::json uiActions_=nlohmann::json::array(),uiHistory_=nlohmann::json::array();
    nlohmann::json uiErrors_=nlohmann::json::array(),widgets_=nlohmann::json::object();
    std::size_t uiCursor_ = 0;
    bool injectedMouseDown_ = false;
    bool injectedClickPending_ = false;
    bool injectedFocus_=true;
    std::array<float,2> uiMousePosition_{0,0};
    std::array<float,4> imageRect_{};
    std::array<float,3> gizmoDragStartRotation_{},gizmoDragStartScale_{};
#ifdef AZURERENDER_HAS_IMGUI
    ImGuiTextFilter settingsFilter_;
#endif
#ifdef AZURERENDER_HAS_IMGUI
    EditorNotifications notifications_;
    std::unique_ptr<EditorActions> actions_;
#endif
    SettingsState settingsState_;
    DeveloperToolsPreference developerTools_{EditorWorkspace::configDirectory()};
    bool settingsSaveRequested_=false,compactPreference_=false;
    bool buildReplace_=false, buildArchive_=false, buildTestLaunch_=false;
    bool buildFilterExamples_=false;
    std::vector<std::string> buildKeepExamples_, buildExampleChoices_;
    std::string buildExampleError_;
#ifdef AZURERENDER_HAS_IMGUI
    std::unique_ptr<ui::PreviewImage> buildPreview_;
    std::unique_ptr<StudioLightPicker> studioLights_;
    ImGuiTextFilter consoleFilter_;
#endif
    int consoleLevel_ = 0;
    ConsoleLogModel consoleLogs_;
    bool consoleAutoFollow_=true;
    nlohmann::json consoleView_=nlohmann::json::object();
    std::string consoleLastLine_;
    std::string consoleLastFeedback_;
    std::string consoleTaskReveal_;
    bool navigationUsed_=false;
    std::string prefabInstance_,installPath_,outputPath_;
};

}  // namespace azurerender
