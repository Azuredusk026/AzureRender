#pragma once
#include "app/ApplicationFrontend.hpp"
#include "app/EditorHostState.hpp"

namespace azurerender {
class EditorFrontend final : public ApplicationFrontend {
public:
    explicit EditorFrontend(AzureRenderApp& app);
    RuntimeServices runtimeServices(EngineKernel& kernel) override;
    SettingRegistry* settingsRegistry() override;
    std::string userSettingsPath(std::string path) override;
    void settingsStarted() override;
    bool needsObservations() const override;
    std::optional<std::size_t> observedNodeCount() const override;
    bool acceptsEditorEvents() const override;
    void queueEditorEvent(const nlohmann::json& event) override;
    void registerObservations(ObservationRegistry&,ValidationCallbacks&) override;
    void validationReady() override;
    void configureAutomation() override;
    bool automationComplete() const override;
    bool hasDocumentSession() const override;
    void synchronizeRuntime() override;
    void invalidateAssetPreviews() override;
    void bindGameUi(GameUi*) override;
    bool pollSuspended() override;
    void beforeSurfaceWait() override;
    void releaseSurfaceViews() override;
    void clearViewportTextures() override;
    void bindViewportTextures() override;
    bool shouldClose() override;
    void pollEvents() override;
    void attachSession() override;
    void detachSession() override;
    void initializeInterface() override;
    void initializeDeveloperViews() override;
private:
    EditorHostState state_;
    AzureRenderApp& app_;
};
}
