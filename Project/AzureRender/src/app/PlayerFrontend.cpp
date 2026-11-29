#include "app/ApplicationFrontend.hpp"
#include "app/AzureRenderApp.hpp"

namespace azurerender {
class PlayerFrontend final : public ApplicationFrontend {
  public:
    explicit PlayerFrontend(AzureRenderApp &app) : app_(app) {}
    void validateHostOptions() override {
        if (!app_.runOptions_.shaderReloadConfig.empty() || !app_.runOptions_.previewViews.empty())
            throw std::invalid_argument("Developer rendering tools require the AzureRender host");
    }
    void installTextInput() override {
        if (auto *window = app_.frontend_->nativeHandle()) {
            glfwSetCharCallback(window, [](GLFWwindow *source, unsigned int character) {
                auto *app = static_cast<AzureRenderApp *>(glfwGetWindowUserPointer(source));
                if (app && app->gameUi_)
                    app->gameUi_->character(character);
            });
        }
    }
    bool shouldClose() override { return app_.frontend_->shouldClose(); }
    void pollEvents() override { app_.frontend_->pollEvents(); }

  private:
    AzureRenderApp &app_;
};
std::unique_ptr<ApplicationFrontend> makeApplicationFrontend(AzureRenderApp &app) {
    return std::make_unique<PlayerFrontend>(app);
}
} // namespace azurerender
