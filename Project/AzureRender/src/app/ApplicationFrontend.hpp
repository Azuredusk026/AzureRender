#pragma once
#include <memory>
#include <string>
#include <optional>
#include <vector>
#include <iosfwd>
#include <vulkan/vulkan.h>
#include <nlohmann/json_fwd.hpp>
#include "app/EngineKernel.hpp"
class AzureRenderApp;

namespace azurerender {
class GameUi;
class GameUiPreview;
struct SceneRendererCapabilities;
struct RendererSceneState;
struct CameraPickRay;
struct RenderContext;
struct RenderSettings;
struct SceneFrameData;
class RenderGraph;
struct RenderGraphSnapshot;
struct GroundGridUniform {
    std::array<float, 16> viewProjection{};
    std::array<float, 4> minor{}, major{}, xAxis{}, zAxis{}, options{};
};
static_assert(sizeof(GroundGridUniform) == 144);
class ObservationRegistry;
struct ValidationCallbacks;
class ApplicationFrontend {
  public:
    virtual ~ApplicationFrontend() = default;
    virtual bool hasDocumentSession() const { return false; }
    virtual void synchronizeRuntime() {}
    virtual void invalidateAssetPreviews() {}
    virtual void bindGameUi(GameUi *) {}
    virtual GameUiPreview* uiPreview() { return nullptr; }
    virtual bool pollSuspended() { return true; }
    virtual void beforeSurfaceWait() {}
    virtual void releaseSurfaceViews() {}
    virtual void clearViewportTextures() {}
    virtual void bindViewportTextures() {}
    virtual void retireFrameViews() {}
    virtual void synchronizeViewportCamera() {}
    virtual void applyAllocationPreview(RenderSettings&) const {}
    virtual void refreshSceneAssets() {}
    virtual void drawPanels(unsigned) {}
    virtual void applyViewportDiagnostic() {}
    // Host-owned callbacks are invoked only for explicitly requested graph inspection.
    virtual void captureGraph(std::size_t, RenderGraphSnapshot&&, double, std::uint64_t) {}
    virtual void retireTimings(std::size_t, double, const std::vector<float>&) {}
    virtual void cancelFrameViews() {}
    virtual void submitFrameViews() {}
    virtual VkExtent2D fixedViewportExtent() const { return {}; }
    virtual bool readyForViewportResize() const { return true; }
    virtual void updateGizmoScreenData() {}
    virtual bool pickProjectNode(const RendererSceneState *, const CameraPickRay &) { return false; }
    virtual void appendHud(std::ostream &) const {}
    virtual void configureGrid(GroundGridUniform &) const {}
    virtual void scheduleFrameViews(RenderGraph &, const SceneFrameData &, const RenderContext &) {}
    virtual void recordInterface(VkCommandBuffer, unsigned) {}
    virtual void setViewCommandBuffer(VkCommandBuffer) {}
    virtual bool applyProjectViewConfiguration() { return false; }
    virtual void validateHostOptions() {}
    virtual void installTextInput() {}
    virtual bool supportsEditorUi() const { return false; }
    virtual void endSceneChanges() {}
    virtual void finishDeveloperViews() {}
    virtual std::optional<SceneDocument> viewDocument() const { return std::nullopt; }
    virtual void extendRuntimeReport(nlohmann::json &) const {}
    virtual std::string shaderDirectory(std::string fallback) const { return fallback; }
    virtual bool loadSceneRenderer(const SceneRendererCapabilities &, const RenderContext &) { return false; }
    virtual scene::SceneDescription describeScene(const SceneDocument &document) const {
        return document.renderDescription();
    }
    virtual bool ownsGameInput() const { return true; }
    virtual void resolvePointerFocus(bool &, bool &) {}
    virtual std::optional<double> advanceSession(double) { return std::nullopt; }
    virtual bool editingCamera() const { return false; }
    virtual void appendPreviewAnimations(SceneFrameData &) {}
    virtual void prepareSceneSnapshot(SceneFrameData &, bool,
                                      const std::shared_ptr<const scene::SceneDescription> &) {}
    virtual void applyViewportCamera() {}
    virtual void applyGizmoTransform(SceneFrameData &) {}
    virtual void stopSessionOperations() {}
    virtual void releaseDeveloperViews() {}
    virtual void shutdownInterface() {}
    virtual void releaseInterface() {}
    virtual bool acceptsScroll(bool) const { return true; }
    virtual bool acceptsKey(bool, bool) const { return true; }
    virtual bool handleSimulationKey(RuntimeLifecycle *, int, int) { return false; }
    virtual bool handleEditorShortcut(int, int) { return false; }
    virtual bool shouldClose() = 0;
    virtual void pollEvents() = 0;
    virtual RuntimeServices runtimeServices(EngineKernel &kernel) { return kernel.services(); }
    virtual SettingRegistry *settingsRegistry() { return nullptr; }
    virtual std::string userSettingsPath(std::string path) { return path; }
    virtual void settingsStarted() {}
    virtual bool needsObservations() const { return false; }
    virtual void registerObservations(ObservationRegistry &, ValidationCallbacks &) {}
    virtual void validationReady() {}
    virtual std::optional<std::size_t> observedNodeCount() const { return std::nullopt; }
    virtual bool acceptsEditorEvents() const { return false; }
    virtual void queueEditorEvent(const nlohmann::json &) {
        throw std::logic_error("Editor input requires an editor host");
    }
    virtual bool automationComplete() const { return true; }
    virtual void configureAutomation() {}
    virtual void attachSession() {}
    virtual void detachSession() {}
    virtual void initializeInterface() {}
    virtual void initializeDeveloperViews() {}
};
std::unique_ptr<ApplicationFrontend> makeApplicationFrontend(AzureRenderApp &);
} // namespace azurerender
