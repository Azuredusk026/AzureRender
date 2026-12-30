#pragma once
#include "app/ApplicationFrontend.hpp"
#include "app/EditorHostState.hpp"
#include "ecs/World.hpp"
#include "editor/workbench/RenderTelemetry.hpp"

namespace azurerender {
class EditorFrontend final : public ApplicationFrontend {
  public:
    explicit EditorFrontend(AzureRenderApp &app);
    RuntimeServices runtimeServices(EngineKernel &kernel) override;
    SettingRegistry *settingsRegistry() override;
    std::string userSettingsPath(std::string path) override;
    void settingsStarted() override;
    bool needsObservations() const override;
    std::optional<std::size_t> observedNodeCount() const override;
    bool acceptsEditorEvents() const override;
    void queueEditorEvent(const nlohmann::json &event) override;
    void registerObservations(ObservationRegistry &, ValidationCallbacks &) override;
    void validationReady() override;
    void configureAutomation() override;
    bool automationComplete() const override;
    bool hasDocumentSession() const override;
    void synchronizeRuntime() override;
    void invalidateAssetPreviews() override;
    void bindGameUi(GameUi *) override;
    GameUiPreview* uiPreview() override;
    bool pollSuspended() override;
    void beforeSurfaceWait() override;
    void releaseSurfaceViews() override;
    void clearViewportTextures() override;
    void bindViewportTextures() override;
    void retireFrameViews() override;
    void synchronizeViewportCamera() override;
    void applyAllocationPreview(RenderSettings&) const override;
    void refreshSceneAssets() override;
    void drawPanels(unsigned imageIndex) override;
    void applyViewportDiagnostic() override;
    void captureGraph(std::size_t, RenderGraphSnapshot&&, double, std::uint64_t) override;
    void retireTimings(std::size_t, double, const std::vector<float>&) override;
    void cancelFrameViews() override;
    void submitFrameViews() override;
    VkExtent2D fixedViewportExtent() const override;
    bool readyForViewportResize() const override;
    void updateGizmoScreenData() override;
    bool pickProjectNode(const RendererSceneState *sceneState, const CameraPickRay &ray) override;
    void appendHud(std::ostream &text) const override;
    void configureGrid(GroundGridUniform &grid) const override;
    void scheduleFrameViews(RenderGraph &graph, const SceneFrameData &frame,
                            const RenderContext &sceneContext) override;
    void recordInterface(VkCommandBuffer commandBuffer, unsigned imageIndex) override;
    void setViewCommandBuffer(VkCommandBuffer next) override;
    bool applyProjectViewConfiguration() override;
    bool supportsEditorUi() const override;
    void endSceneChanges() override;
    void finishDeveloperViews() override;
    std::optional<SceneDocument> viewDocument() const override;
    void extendRuntimeReport(nlohmann::json &data) const override;
    std::string shaderDirectory(std::string fallback) const override;
    bool loadSceneRenderer(const SceneRendererCapabilities &capabilities,
                           const RenderContext &context) override;
    scene::SceneDescription describeScene(const SceneDocument &document) const override;
    bool ownsGameInput() const override;
    void resolvePointerFocus(bool &focused, bool &captureRequested) override;
    std::optional<double> advanceSession(double delta) override;
    bool editingCamera() const override;
    void appendPreviewAnimations(SceneFrameData &frame) override;
    void prepareSceneSnapshot(SceneFrameData &frame, bool hasGameScene,
                              const std::shared_ptr<const scene::SceneDescription> &gameDescription) override;
    void applyViewportCamera() override;
    void applyGizmoTransform(SceneFrameData &frame) override;
    void stopSessionOperations() override;
    void releaseDeveloperViews() override;
    void shutdownInterface() override;
    void releaseInterface() override;
    bool acceptsScroll(bool captured) const override;
    bool acceptsKey(bool gameOwnsInput, bool escape) const override;
    bool handleSimulationKey(RuntimeLifecycle *runtime, int key, int action) override;
    bool handleEditorShortcut(int key, int action) override;
    bool shouldClose() override;
    void pollEvents() override;
    void attachSession() override;
    void detachSession() override;
    void initializeInterface() override;
    void initializeDeveloperViews() override;

  private:
    struct PendingCapture {
        FrameRenderTelemetry frame;
        std::string document;
        std::uint64_t localSerial = 0;
    };
    std::map<std::size_t, PendingCapture> pendingCaptures_;
    std::string layeredDocument_;
    std::uint64_t layeredRevision_ = 0, layeredAssets_ = 0;
    ecs::World previewVolumes_;
    void updateGraphCapture();
    void refreshStudioLight();
    EditorHostState state_;
    AzureRenderApp &app_;
};
} // namespace azurerender
