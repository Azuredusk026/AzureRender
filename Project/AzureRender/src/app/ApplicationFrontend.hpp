#pragma once
#include <memory>
#include <string>
#include <optional>
#include <iosfwd>
#include <vulkan/vulkan.h>
#include <nlohmann/json_fwd.hpp>
#include "app/EngineKernel.hpp"
class AzureRenderApp;

namespace azurerender {
class GameUi;
struct RendererSceneState;
struct CameraPickRay;
struct RenderContext;
struct SceneFrameData;
class RenderGraph;
struct GroundGridUniform {
    std::array<float,16> viewProjection{};
    std::array<float,4> minor{},major{},xAxis{},zAxis{},options{};
};
static_assert(sizeof(GroundGridUniform)==144);
inline std::string printableHudText(std::string value, const std::size_t limit) {
        for (char& character : value) {
            const unsigned char code =
                static_cast<unsigned char>(character);
            if (code < 32 || code > 126) {
                character = '?';
            }
        }
        if (value.size() > limit) {
            value.resize(limit);
        }
        return value;
}
class ObservationRegistry;
struct ValidationCallbacks;
class ApplicationFrontend {
public:
    virtual ~ApplicationFrontend()=default;
    virtual bool hasDocumentSession() const {return false;}
    virtual void synchronizeRuntime() {}
    virtual void invalidateAssetPreviews() {}
    virtual void bindGameUi(GameUi*) {}
    virtual bool pollSuspended() {return true;}
    virtual void beforeSurfaceWait() {}
    virtual void releaseSurfaceViews() {}
    virtual void clearViewportTextures() {}
    virtual void bindViewportTextures() {}
    virtual void retireFrameViews() {}
    virtual void synchronizeViewportCamera() {}
    virtual void refreshSceneAssets() {}
    virtual void drawPanels(unsigned) {}
    virtual void applyViewportDiagnostic() {}
    virtual void cancelFrameViews() {}
    virtual void submitFrameViews() {}
    virtual bool readyForViewportResize() const {return true;}
    virtual void updateGizmoScreenData() {}
    virtual bool pickProjectNode(const RendererSceneState*,const CameraPickRay&) {return false;}
    virtual void appendHud(std::ostream&) const {}
    virtual void configureGrid(GroundGridUniform&) const {}
    virtual void scheduleFrameViews(RenderGraph&,const SceneFrameData&,const RenderContext&) {}
    virtual void recordInterface(VkCommandBuffer,unsigned) {}
    virtual void setViewCommandBuffer(VkCommandBuffer) {}
    virtual bool shouldClose()=0;
    virtual void pollEvents()=0;
    virtual RuntimeServices runtimeServices(EngineKernel& kernel) {return kernel.services();}
    virtual SettingRegistry* settingsRegistry() {return nullptr;}
    virtual std::string userSettingsPath(std::string path) {return path;}
    virtual void settingsStarted() {}
    virtual bool needsObservations() const {return false;}
    virtual void registerObservations(ObservationRegistry&,ValidationCallbacks&) {}
    virtual void validationReady() {}
    virtual std::optional<std::size_t> observedNodeCount() const {return std::nullopt;}
    virtual bool acceptsEditorEvents() const {return false;}
    virtual void queueEditorEvent(const nlohmann::json&) {throw std::logic_error("Editor input requires an editor host");}
    virtual bool automationComplete() const {return true;}
    virtual void configureAutomation() {}
    virtual void attachSession() {}
    virtual void detachSession() {}
    virtual void initializeInterface() {}
    virtual void initializeDeveloperViews() {}
};
std::unique_ptr<ApplicationFrontend> makeApplicationFrontend(AzureRenderApp&);
}
