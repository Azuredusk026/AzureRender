#include "app/ApplicationFrontend.hpp"
#include "app/AzureRenderApp.hpp"

namespace azurerender {
class PlayerFrontend final : public ApplicationFrontend {
public:
    explicit PlayerFrontend(AzureRenderApp& app):app_(app){}
    bool shouldClose() override {return app_.frontend_->shouldClose();}
    void pollEvents() override {app_.frontend_->pollEvents();}
private:
    AzureRenderApp& app_;
};
std::unique_ptr<ApplicationFrontend> makeApplicationFrontend(AzureRenderApp& app){
    return std::make_unique<PlayerFrontend>(app);
}
}
