#pragma once
#include "editor/console/ConsoleLogModel.hpp"

#include "EditorCameraController.hpp"
#include "EditorSession.hpp"
#include "runtime/GameUi.hpp"
#include "IEditorPanel.hpp"
#include "EditorWorkspace.hpp"
#include "ui/NodeGraphCanvas.hpp"
#include "platform/FileDropEvent.hpp"
#include <deque>

#include <vulkan/vulkan.h>

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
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
namespace story { class TimelineAudition; class GraphView; class LayoutPreview; struct ChoiceDraft; struct VariableDraft; struct CastDraft; }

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
    void drawNprStudyPanel(PanelContext&);
    void updateStudyWorkspace(bool initial);
    bool studyWorkspace_=false;
    std::filesystem::path layoutDirectory_;
    std::string projectOpenPath_,projectDestination_,projectName_="New Project";
    int projectTemplate_=0,settingsCategory_=0;

#ifdef AZURERENDER_HAS_IMGUI
    void cancelViewportGizmo();
    bool drawViewportGizmo(ImVec2 origin,ImVec2 size);
    void drawPathInput(const char* label,std::string& value,const std::string& purpose,bool directory,const std::vector<std::string>& extensions={});
#endif
    std::array<float,16> viewportGizmoMatrix_{};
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
    std::string prefabOutputPath_="assets:/NewPrefab.azureprefab",prefabOverrideInstance_,prefabFieldScope_;
    std::string prefabDocument_,prefabSelectionNode_;
    std::set<std::string> prefabSelectedFields_;
    std::string scriptTemplateBackend_="lua",scriptTemplatePath_="assets:/NewBehaviour.lua",problemSearch_;
    struct ScriptCreationReceipt {
        std::filesystem::path project;
        std::string asset;
        std::string path;
    };
    std::optional<ScriptCreationReceipt> scriptCreation_;
    std::string displayedDocument_,documentCloseTarget_;
    nlohmann::json storySnapshot_;
    std::uint64_t storySnapshotRevision_=0;
    std::string storyDraftNode_,storyDraftSpeaker_,storyDraftText_,storyDraftExpression_,storyDraftPreset_,storyDraftTheme_;
    float storyDraftTransition_=0;
    float storyDraftPoseX_=0, storyDraftPoseY_=0, storyDraftPoseScale_=1;
    std::string storyDraftPoseActor_;
    std::string storyDraftAudioEntity_;
    float storyDraftAudioVolume_=1, storyDraftAudioFade_=0;
    bool storyViewportPoseDrag_=false;
    float storyViewportPoseStartX_=0, storyViewportPoseStartY_=0, storyViewportPoseStartScale_=1;
    float storyViewportPoseDragX_=0, storyViewportPoseDragY_=0;
    std::shared_ptr<story::ChoiceDraft> storyChoices_;
    std::shared_ptr<story::VariableDraft> storyVariables_;
    std::shared_ptr<story::CastDraft> storyCastDraft_;
    std::string storyGraphSearch_, storyCastId_, storyCastName_, storyCastColor_;
    enum class StoryMode { Writing, Timeline, Explore, Layout };
    StoryMode storyMode_ = StoryMode::Writing;
    std::string storyDocumentId_;
    int storyActiveFrame_ = -2;
    struct StoryTimelineState {
        std::string node, actor, lane, audio;
        std::shared_ptr<story::TimelineAudition> audition;
        unsigned cueStarts = 0;
        bool sound = true;
        int selected = -1;
        bool running = false, scrubbing = false, drag = false, preview = false, resize = false;
        double time = 0, duration = 1, mouseX = 0, start = 0, requested = -1;
        nlohmann::json original, draft;
    } storyTimeline_;
    struct StoryHotspotState {
        nlohmann::json original, draft, drawn;
        std::string selected, node;
        int drag = -1; // -1 idle, 0 move, 1..4 corners, 5 draw.
        bool create = false;
        std::array<float, 2> start{};
        std::array<float, 4> rect{};
    } storyHotspot_;
    float storySkinFontScale_=1, storySkinOpacity_=1;
    std::array<float,4> storySkinDialogMargin_{12,12,12,12};
    std::string storyError_;
    ui::NodeGraphCanvasState storyGraphState_;
    std::shared_ptr<story::GraphView> storyGraph_;
    std::shared_ptr<story::LayoutPreview> storyLayout_;
    void drawStoryLayout(const nlohmann::json& document);
    void drawStoryLayoutOverlay(bool hovered);
    void commitStoryLayout(bool reset=false);
    void drawCapturePanel(PanelContext& context);
    void drawConsolePanel(PanelContext& context);
    void drawBuildPanel(PanelContext& context);
    void drawExampleSelection();
    void drawAnimationPanel(PanelContext& context);
    void drawWorkbenchPresetsPanel();
    void drawStoryWritingPanel();
    std::string drawStoryChecks(bool idle);
    void drawStoryCast(const nlohmann::json& document,const nlohmann::json& node,bool idle);
    std::string drawStoryVariables(const nlohmann::json& document,const nlohmann::json& node,bool idle);
    void drawStoryChoices(const nlohmann::json& document,const nlohmann::json& node,bool idle);
    void drawStoryTimeline(const nlohmann::json& document, const nlohmann::json& node);
    void drawStoryHotspots(const nlohmann::json& document);
    void drawStoryHotspotOverlay(bool hovered);
    void commitStoryHotspot(const char* action, const nlohmann::json& value);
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
    bool viewportFocused_ = false;
    bool viewportAcceptsShortcuts_ = false;
    bool gameCaptureRequested_ = false;
    bool gameInputAllowed_ = false;
    bool initialized_ = false;
    std::uint64_t debugLineCount_ = 0;
    bool dockingLayoutInitialized_ = false;
    bool workspaceRebuildRequested_ = false;
    bool focusDrafts_ = false;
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
    int settingSourceIndex_=0;
    std::string settingDiagnostic_;
    bool settingsSaveRequested_=false,compactPreference_=false;
    bool buildReplace_=false, buildArchive_=false, buildTestLaunch_=false;
    bool buildFilterExamples_=false;
    std::vector<std::string> buildKeepExamples_, buildExampleChoices_;
    std::string buildExampleError_;
#ifdef AZURERENDER_HAS_IMGUI
    std::unique_ptr<ui::PreviewImage> buildPreview_;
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
