#pragma once
#include <memory>
#include <string>
#include <optional>
#include <nlohmann/json_fwd.hpp>
#include "app/EngineKernel.hpp"
class AzureRenderApp;

namespace azurerender {
class ObservationRegistry;
struct ValidationCallbacks;
class ApplicationFrontend {
public:
    virtual ~ApplicationFrontend()=default;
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
