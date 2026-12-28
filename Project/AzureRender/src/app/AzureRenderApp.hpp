#pragma once
#include <chrono>
#include <deque>
#include <filesystem>

#include "AzureRenderOptions.hpp"
#include "render/MainLightShadowLayout.hpp"
#include "app/DeviceSwapchainHost.hpp"
#include "rhi/LocalRead.hpp"
#include "app/ApplicationFrontend.hpp"
#include "app/EngineKernel.hpp"
#include "runtime/RuntimeRenderSnapshotCache.hpp"
#include "runtime/ResourceFrameTrace.hpp"
#include "app/CaptureReplayService.hpp"
#include "app/GpuTimingCsv.hpp"
#include "app/HudGeometry.hpp"
#include "app/DisplayPipelines.hpp"
#include "app/TechnicalSequence.hpp"
#include "app/QaProfile.hpp"
#include "platform/HostFrontend.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/GameUi.hpp"
#include "render/GameUiRenderer.hpp"
#include "render/features/layered2d/Layered2D.hpp"
#include "render/features/lens/ScreenLens.hpp"
#include "assets/GltfLoader.hpp"
#include "render/RenderSettings.hpp"
#include "render/BloomPyramid.hpp"
#include "render/ColorGradingLutGpu.hpp"
#include "render/ScreenBlackoutGpu.hpp"
#include "render/FrameHold.hpp"
#include "render/ScreenEffectGpu.hpp"
#include "runtime/ScreenEffects.hpp"
#include "render/RenderViewService.hpp"
#include "render/SpatialAntiAliasing.hpp"
#include "render/TemporalReconstruction.hpp"
#include "render/SceneMultisampling.hpp"
#include "render/TransientResourcePool.hpp"
#include "resources/ResourceLocator.hpp"
#include "resources/PreparedResourcePaths.hpp"
#include "rhi/GpuAllocator.hpp"
#include "rhi/UploadRingBuffer.hpp"
#include "rhi/VulkanRhi.hpp"
#include "app/FrameExecutionHost.hpp"

#include <GLFW/glfw3.h>

#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {
struct EditorHostState;
class EditorFrontend;
class PlayerFrontend;
class EditorSession;
class EditorContext;
class EditorAutomation;
class ImGuiEditorLayer;
class ISceneRenderer;
struct RenderContext;
struct SceneFrameData;
struct ScreenObjectVisibilityNumerics;
struct ProjectReferenceViews;
}

namespace azurerender::rhi { class VulkanPipelineCache;struct RenderPassDesc; }

class AzureRenderApp final {
    friend class azurerender::EditorFrontend;
    friend class azurerender::PlayerFrontend;
public:
    AzureRenderApp();
    explicit AzureRenderApp(azurerender::HostFrontendFactory frontendFactory);
    AzureRenderApp(const AzureRenderApp&) = delete;
    AzureRenderApp& operator=(const AzureRenderApp&) = delete;
    ~AzureRenderApp();

    void run(const AzureRenderOptions& options = {});
    void run(const AzureRenderOptions& options, const std::filesystem::path& saveRoot);
    std::shared_ptr<azurerender::EditorContext> showProjectCenter(const AzureRenderOptions& options, const std::string& initialProject = {});
    [[nodiscard]] const azurerender::RenderSettings& currentRenderSettings()
        const { return effectiveRenderSettings_; }

private:
    bool referenceCameraPrograms_=false;
    bool referenceSceneDepthPrograms_=false;
    bool referenceSceneVisibilityPrograms_=false;
    bool referenceSceneObjectVisibilityPrograms_=false;
    std::shared_ptr<const azurerender::ScreenObjectVisibilityNumerics> referenceObjectVisibilityNumerics_;
    void applyProjectReferenceViews(const azurerender::ProjectReferenceViews&);
    void initializeDevtools();
    void pollDevtools();
    void finishDevtools();
    std::pair<std::uint64_t, std::filesystem::path> requestAssetThumbnail(std::string id, bool deferred);
    void invalidatePreviews(bool keepCurrentThumbnails=false);
    nlohmann::json previewOperation(const std::string&,const nlohmann::json&);
    azurerender::RenderViewDescriptor previewDescriptor(const nlohmann::json&);
    azurerender::EngineKernel kernel_;
    azurerender::RuntimeServices activeServices();
    azurerender::SettingRegistry* engineSettings_=nullptr;
    double framePacingWaitMilliseconds_=0;
    std::uint64_t framePacingWaitFrames_=0;
    unsigned lastEffectiveFrameRate_=0;
    std::uint64_t frameRateChanges_=0;
    azurerender::RenderSettings effectiveRenderSettings_;
    void initializeSettings();
    std::uint64_t settingsRevision_=0;
    azurerender::CaptureReplayService captureReplay_;
    void initializeValidation();
    void finishValidation();
    azurerender::MainLightShadowLayout mainLightShadow_;
    bool spatialUpscaling_ = true;
    static constexpr std::size_t kMaxFramesInFlight = 2;
    static constexpr std::uint32_t kTimestampQueryCount = 4;
    static constexpr std::uint32_t kMaximumTimedPasses = 64;
    static constexpr VkFormat kHdrSceneColorFormat = azurerender::DeviceSwapchainHost::kHdrSceneColorFormat;

    using GroundGridUniform=azurerender::GroundGridUniform;

    struct GpuTimingAccumulator {
        std::uint64_t samples = 0;
        double shadowTotalMs = 0.0;
        double sceneTotalMs = 0.0;
        double postProcessTotalMs = 0.0;
        double frameTotalMs = 0.0;
        double frameMinMs = 0.0;
        double frameMaxMs = 0.0;
        // Retained per-frame totals so the report can publish percentiles
        // instead of averages alone. Percentiles are the meaningful signal for
        // frame-time regressions because a single stall moves max but not mean.
        std::deque<double> frameSamplesMs;
    };

    // Per-frame draw submission counters. These are the primary evidence that
    // a structural change actually reduced CPU-side submission cost, so they
    // are collected whenever GPU timing is enabled.
    using SceneFrameTimes = std::array<double, 7>;
    struct SubmissionCounters {
        std::uint64_t indirectDrawCalls = 0;
        std::uint64_t instances = 0;
        std::uint64_t visibleInstances = 0;
        double recordingMilliseconds = 0.0;
        double graphPreparationMilliseconds = 0.0;
        double workerWaitMilliseconds = 0.0;
        double graphExecutionMilliseconds = 0.0;
        std::uint64_t frameAttempts = 0;
        std::uint64_t completedCpuFrames = 0;
        double frameSlotWaitMilliseconds = 0.0;
        double acquireMilliseconds = 0.0;
        double submitMilliseconds = 0.0;
        double presentMilliseconds = 0.0;
        double cpuFrameMilliseconds = 0.0;
        std::deque<double> workSamplesMs, totalSamplesMs, waitSamplesMs, physicsSamplesMs;
        std::deque<std::size_t> physicsStepCounts;
        // Kept in lockstep with workSamplesMs, including the rolling eviction.
        std::deque<std::array<double, 6>> workStagesMs;
        std::deque<SceneFrameTimes> sceneFrameTimesMs;
        std::deque<std::array<double, 5>> levelPollTimesMs;
        double preloadMs = 0, rendererCommitMs = 0, rendererFallbackMs = 0;
        std::uint64_t workerRecordedPasses = 0;
        std::uint64_t workerRecordedChunks = 0;
        std::uint64_t frames = 0;
        std::uint64_t drawCalls = 0;
        std::uint64_t descriptorSetBinds = 0;
        std::uint64_t pipelineBinds = 0;
        std::uint64_t pushConstantUpdates = 0;
    };

    using HudVertex = azurerender::HudVertex;

    azurerender::HostFrontendFactory frontendFactory_;
    azurerender::EditorHostState* editorState_=nullptr; // Owned by the editor frontend.
    std::unique_ptr<azurerender::ApplicationFrontend> applicationFrontend_;
    std::unique_ptr<azurerender::HostFrontend> frontend_;
    azurerender::SceneDocument playerSceneScratch_;
    azurerender::ResourceFrameTrace resourceFrameSamples_;
    std::uint64_t sampledLevelRevision_=0;
    std::unique_ptr<azurerender::GameUiRenderer> gameUiRenderer_;
    std::unique_ptr<azurerender::GameUi> gameUi_;
    std::string gameUiPath_;
    std::optional<azurerender::HostPointerState> replayPointer_;
    std::uint64_t layeredUiRevision_ = 0;
    std::unique_ptr<azurerender::Layered2D> layered2D_;
    std::unique_ptr<azurerender::ScreenLens> screenLens_;
    std::shared_ptr<const azurerender::Layered2DScene> layeredPreview_;
    std::filesystem::path layeredPreviewPath_;
    std::shared_ptr<const azurerender::Layered2DState> layeredPreviewSample_;
    std::optional<double> layeredPreviewSeconds_;
    void requestEditorSceneReload(bool retainCompatiblePreviews);
    void rebuildEditorSceneRenderer();
    void advanceEditorSceneReload();
    void discardEditorSceneReload(bool restart=false);
    std::uint64_t gameplayFrame_=0,uiSerial_=0,uiDrawCalls_=0,animationFrames_=0,audioStarts_=0;
    std::uint64_t editorPreviewFrames_=0;
    std::vector<std::string> presentationErrors_;
    double pausedTimeOffset_ = 0.0;
    double postProcessSeconds_ = 0.0;
    bool framebufferResized_ = false;

    azurerender::DeviceSwapchainHost gpu_;
    std::vector<VkQueryPool> timestampQueryPools_;
    std::array<std::vector<std::string>, kMaxFramesInFlight> timestampPassNames_;
    struct GpuPassTimingSummary {std::string name;std::uint64_t samples=0;double totalMs=0,minMs=0,maxMs=0;};
    std::vector<GpuPassTimingSummary> gpuPassTiming_;
    void collectGpuPassTiming(std::size_t frameIndex, bool includeCli, std::vector<float>* inspection);
    bool graphCapture_ = false;
    bool timestampActive() const noexcept {
        return runOptions_.gpuTimingEnabled || (graphCapture_ && !timestampQueryPools_.empty());
    }
    std::array<bool, kMaxFramesInFlight> timestampQuerySubmitted_{};
    struct TimedSubmission {
        std::uint64_t frame=0;
        azurerender::RenderSettings::RenderPath path{};
        std::uint64_t localSerial=0;
        bool inspected=false;
        // An in-flight level may move from the active to the prepared slot.
        // Only a matching live owner may read its local query pool.
        const azurerender::ISceneRenderer* localOwner=nullptr;
    };
    std::array<TimedSubmission,kMaxFramesInFlight> timedSubmissions_{};
    std::optional<azurerender::RenderSettings::RenderPath> measuredPath_;
    bool mixedPaths_=false;
    std::chrono::steady_clock::time_point lastPresentReturn_{};
    std::deque<std::uint64_t> presentReturnFrames_;
    std::deque<double> presentReturnIntervalsMs_;
    std::deque<azurerender::rhi::LocalReadSample> localReadSamples_;
    GpuTimingAccumulator gpuTiming_;
    std::optional<azurerender::GpuTimingCsv> gpuTimingCsv_;
    SubmissionCounters submissionCounters_;
    // All per-frame CPU-to-GPU uploads are slices of this ring.
    azurerender::rhi::UploadRingBuffer uploadRing_;
    // Resource creation backend handed to scene renderers.
    std::unique_ptr<azurerender::rhi::VulkanPipelineCache> pipelineCache_;
    std::unique_ptr<azurerender::rhi::VulkanRhi> rhi_;
    VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
    bool materialStencil_ = false;
    VkExtent2D renderExtent_{};
    VkExtent2D sceneRenderExtent_{};
    void updateSceneRenderExtent();
    VkExtent2D requestedEditorViewportExtent_{};
    bool editorViewportResizeRequested_ = false;
    std::vector<azurerender::rhi::GpuImage> editorViewportImages_;
    std::vector<VkImageView> editorViewportImageViews_;
    VkSampler editorViewportSampler_ = VK_NULL_HANDLE;
    std::vector<azurerender::rhi::GpuImage> sceneColorImages_;
    std::vector<VkImageView> sceneColorImageViews_;
    std::vector<VkFramebuffer> swapchainFramebuffers_;
    std::vector<VkFramebuffer> postProcessFramebuffers_;
    azurerender::SceneUpscalingHistory sceneUpscaling_;
    std::vector<std::unique_ptr<azurerender::SpatialAntiAliasing>> spatialAntiAliasing_;
    std::unique_ptr<azurerender::MotionVectorTarget> sharedMotion_;
    std::unique_ptr<azurerender::TemporalReconstruction> temporalReconstruction_;
    // One surface allocation can serve both the active and preloaded renderer.
    // Only the active renderer may publish it to the frame graph.
    std::unique_ptr<azurerender::SceneMultisampling> multisampleTargets_;
    azurerender::SceneMultisampling* sceneMultisampling_ = nullptr;
    std::string multisampleAllocationError_;
    bool multisampleRequested_=false;
    std::string multisampleFallback_;
    bool temporalRequested_=false;
    std::string temporalFallback_;
    std::vector<VkFramebuffer> editorUiFramebuffers_;
    std::vector<azurerender::rhi::GpuImage> depthImages_;
    std::vector<VkImageView> depthImageViews_;
    std::vector<VkImageView> depthStencilViews_;
    VkFormat normalFormat_ = VK_FORMAT_R8G8B8A8_UNORM;
    std::vector<azurerender::rhi::GpuImage> normalImages_;
    std::vector<VkImageView> normalImageViews_;
    std::vector<azurerender::rhi::GpuImage> displayMaskImages_;
    std::vector<VkImageView> displayMaskImageViews_;
    VkFormat shadowFormat_ = VK_FORMAT_UNDEFINED;
    azurerender::rhi::GpuImage shadowImage_;
    VkImageView shadowImageView_ = VK_NULL_HANDLE;
    VkSampler shadowSampler_ = VK_NULL_HANDLE;
    VkRenderPass shadowRenderPass_ = VK_NULL_HANDLE;
    VkFramebuffer shadowFramebuffer_ = VK_NULL_HANDLE;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::shared_ptr<const azurerender::rhi::RenderPassDesc> scenePassDescription_;
    VkRenderPass postProcessRenderPass_ = VK_NULL_HANDLE;
    VkRenderPass editorUiRenderPass_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout postProcessDescriptorSetLayout_ = VK_NULL_HANDLE;
    std::vector<azurerender::rhi::GpuBuffer> groundGridUniforms_;
    VkDescriptorPool postProcessDescriptorPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> postProcessDescriptorSets_;
    std::unique_ptr<azurerender::BloomPyramid> bloomPyramid_;
    std::string bloomFallback_;
    std::uint32_t bloomSpread_ = 0;
    bool previewBloomOnly_ = false;
    unsigned bloomAppliedLevels_ = 0;
    void createBloomPyramid();
    std::unique_ptr<azurerender::ColorGradingLutGpu> colorGradingLut_;
    std::string colorGradingLutKey_;
    void synchronizeColorGradingLut(const azurerender::RenderSettings& settings);
    std::optional<azurerender::DisplayPipelines> displayPipelines_;
    VkSampler screenAttachmentSampler_ = VK_NULL_HANDLE;

    azurerender::FrameExecutionHost frameExecution_;
    AzureRenderOptions runOptions_;
    azurerender::ResourceLocator resourceLocator_;
    mutable std::optional<azurerender::PreparedResourcePaths> sceneResourcePaths_;
    azurerender::RuntimeSceneSnapshotCache playerSceneSnapshots_;
    azurerender::RuntimeRenderSnapshotCache playerRenderSceneCache_;
    std::string resolvedAssetPath_;
    // Byte offsets of this frame's HUD vertex slice inside uploadRing_.
    std::array<VkDeviceSize, kMaxFramesInFlight> hudVertexOffsets_{};
    azurerender::HudGeometry hudGeometry_;
    std::array<std::uint32_t, kMaxFramesInFlight> hudVertexCounts_{};
    std::int32_t selectedPrimitiveIndex_ = -1;
    bool ecsRenderableLogged_ = false;
    float pendingPickX_ = 0.0F;
    float pendingPickY_ = 0.0F;
    bool pendingPickRequested_ = false;
    bool pendingPickAdditive_ = false;
    std::array<float, 3> cameraPosition_{2.8F, 2.1F, 3.2F};
    bool gameViewportFocus_ = true, gameCursorPrimed_ = false;
    double gameCursorX_ = 0, gameCursorY_ = 0;
    static void scrollCallback(GLFWwindow* window, double x, double y);
    std::array<float, 3> cameraTarget_{0.0F, 0.0F, 0.0F};
    float rotationAngle_ = 0.0F;
    float rotationSpeed_ = 0.65F;
    double lastRotationTime_ = 0.0;
    bool autoRotate_ = true;
    azurerender::rhi::LocalReadReport localReadReport_;
    azurerender::RenderSettings renderSettings_;
    std::unique_ptr<azurerender::ISceneRenderer> sceneRenderer_;
    std::unique_ptr<azurerender::ISceneRenderer> preparedRenderer_;
    std::string rendererResourceKey_, preparedResourceKey_;
    azurerender::RenderSettings preparedRenderSettings_;
    bool preparedRendererReady_=false;
    std::uint64_t preparedRendererLastSubmission_=0;
    bool hudEnabled_ = false;
    bool editorUiEnabled_ = false;
    azurerender::QaProfile qa_;
    azurerender::TechnicalFrame technicalFrame_;

    void createFrontend(const azurerender::HostFrontendConfig& config);
    void initWindow();
    void initVulkan(const std::string& assetPath);
    void initEditorUi();
    void mainLoop(std::uint64_t smokeFrameLimit);
    unsigned effectiveFrameRateLimit();
    bool effectiveVsync();
    void activatePortfolioOrbit();
    void configureQaHarness();
    void frameQaSubject();
    void updateTechnicalSequenceState(std::uint64_t frameIndex);
    void writeCaptureManifest(std::uint64_t renderedFrames) const;
    void createTimestampQueryPools();
    void drainGpuTimings();
    void collectGpuTiming(std::size_t frameIndex);
    void appendFrameTimingCsv(
        std::size_t frameIndex,
        double shadowMs,
        double sceneMs,
        double postProcessMs,
        double frameMs);
    void printGpuTimingSummary() const;
    [[nodiscard]] static std::string renderPathName(azurerender::RenderSettings::RenderPath);
    void cleanup();

    void openDevice();
    void createSwapchain();
    void createEditorViewportResources();
    void createSceneColorResources();
    void createDepthResources();
    void createNormalResources();
    void createShadowResources();
    void createRenderPass();
    void createPostProcessRenderPass();
    void createEditorUiRenderPass();
    void createPostProcessDescriptorSetLayout();
    void createGraphicsPipeline();
    void createFramebuffers();
    void createPostProcessFramebuffers();
    void createSpatialAntiAliasingResources();
    void createEditorUiFramebuffers();
    void createPostProcessDescriptorSets();
    void updateTemporalDisplayDescriptors();

    void createSceneRenderer();
    void createTemporalResources();
    void createMultisampleResources(const azurerender::SceneMultisampling::SourcePassLease& previous = {});
    void bindSceneSamples(azurerender::RenderContext&, azurerender::SceneMultisampling*) const;
    void prepareSceneSamples(azurerender::RenderContext&, const azurerender::ISceneRenderer&,
                             const azurerender::SceneMultisampling::SourcePassLease& previous = {});
    void publishSceneSamples(const azurerender::RenderContext&);
    bool preloadLevelRenderer(const azurerender::Level& level, bool allowActiveReuse = true);
    void prepareLevelRenderer(const azurerender::Level& level);
    void releasePreparedRenderer();
    void synchronizeEditorRuntime();
    void synchronizeGameUi();
    void updateGameUi(double delta);
    azurerender::PresentationRuntime* activePresentation();
    azurerender::RuntimeLifecycle* activeRuntime();
    azurerender::GameRuntime* activeGame();
    azurerender::IScriptRuntime* activeScripts();
    azurerender::AssetDatabase* activeAssets();
    void buildRenderContext(azurerender::RenderContext& context,
        const azurerender::RenderSettings* frameSettings=nullptr,
        const azurerender::scene::SceneDescription* frameScene=nullptr,
        bool includeScene=true);
    azurerender::scene::SceneDescription resolveRenderDescription(
        const azurerender::SceneDocument& document) const;
    void buildSceneFrameData(azurerender::SceneFrameData& frame, SceneFrameTimes* times);
    nlohmann::json observeGameState();

    void drawFrame();
    void pickPrimitive(float viewportX, float viewportY);
    void updateHudBuffer(std::size_t frameIndex);
    std::string hudText() const;
    void recordCommandBuffer(
        VkCommandBuffer commandBuffer,
        std::uint32_t imageIndex,
        VkBuffer screenshotBuffer,
        const azurerender::SceneFrameData& frame);
    bool recreateSwapchain();
    void recreateEditorViewportResources();
    void rebuildViewportTargets(VkExtent2D view, bool scaleOnly);
    void cleanupEditorViewportResources(bool destroySampler);
    void cleanupSwapchain();

    [[nodiscard]] VkFormat findDepthFormat(bool stencil = false) const;

    static void framebufferResizeCallback(GLFWwindow* window, int width, int height);
    static void fileDropCallback(GLFWwindow* window,int count,const char** paths);
    static void keyCallback(
        GLFWwindow* window,
        int key,
        int scancode,
        int action,
        int modifiers);
    azurerender::ScreenEffectResolver screenEffects_;
    std::unique_ptr<azurerender::ScreenBlackoutGpu> screenBlackout_;
    azurerender::FrameHold screenFrameHold_;
    std::unique_ptr<azurerender::ScreenEffectGpu> heldScreen_;
    std::uint64_t heldScreenSubmission_ = 0;
    bool heldScreenReady_ = false;
    std::unique_ptr<azurerender::ScreenEffectGpu> screenChromatic_;
    std::unique_ptr<azurerender::ScreenEffectGpu> screenMove_;
    std::unique_ptr<azurerender::ScreenEffectGpu> screenSignal_;
    bool screenMovePrecedingBand_ = false;
    std::unique_ptr<azurerender::RenderViewService> roomGlitchViews_;
    azurerender::RenderViewHandle roomGlitchView_ = 0;
    std::unique_ptr<azurerender::RenderViewService> preparedGlitchViews_;
    azurerender::RenderViewHandle preparedGlitchView_ = 0;
    std::shared_ptr<azurerender::SceneViewPreparation> preparedSceneViews_;
    std::pair<std::string,std::string> preparedGlitchKey_;
    std::unique_ptr<azurerender::ScreenEffectGpu> screenGlitch_;
    std::uint32_t glitchVendorId_ = 0;
    std::unique_ptr<azurerender::RenderViewService> createRoomGlitchView(
        const azurerender::RenderContext&, const std::string& rendererId, azurerender::RenderViewHandle&,
        bool deferLoad);
    bool preloadRoomGlitchView(const azurerender::Level&, double budgetMs);
    void releasePreparedGlitchView();
    void clearRoomGlitch();
};
