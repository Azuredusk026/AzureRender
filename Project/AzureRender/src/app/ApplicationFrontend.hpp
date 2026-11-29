#pragma once
#include <memory>
class AzureRenderApp;

namespace azurerender {
class ApplicationFrontend {
public:
    virtual ~ApplicationFrontend()=default;
    virtual bool shouldClose()=0;
    virtual void pollEvents()=0;
    virtual bool automationComplete() const {return true;}
    virtual void configureAutomation() {}
    virtual void attachSession() {}
    virtual void detachSession() {}
    virtual void initializeInterface() {}
    virtual void initializeDeveloperViews() {}
};
std::unique_ptr<ApplicationFrontend> makeApplicationFrontend(AzureRenderApp&);
}
