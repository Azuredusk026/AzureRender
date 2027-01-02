#pragma once

#include "platform/HostFrontend.hpp"

#include <GLFW/glfw3.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace azurerender {

class GlfwFrontend final : public HostFrontend {
public:
    explicit GlfwFrontend(const HostFrontendConfig& config);
    GlfwFrontend(const GlfwFrontend&) = delete;
    GlfwFrontend& operator=(const GlfwFrontend&) = delete;
    ~GlfwFrontend() override;

    [[nodiscard]] GLFWwindow* nativeHandle() const override { return window_; }
    [[nodiscard]] HostPointerState pointerState() const override;
    [[nodiscard]] float contentScale() const override;
    [[nodiscard]] bool keyDown(int key) const override;
    void setCursorCaptured(bool captured) const override;
    [[nodiscard]] bool shouldClose() const override;
    void cancelCloseRequest() const override;
    [[nodiscard]] bool isForeground() const override;
    [[nodiscard]] double timeSeconds() const override;
    [[nodiscard]] std::pair<int, int> framebufferSize() const override;
    [[nodiscard]] std::vector<const char*> requiredVulkanExtensions() const override;
    void applyWindowPresentation(WindowMode mode, WindowResolution resolution, bool alwaysOnTop) override;
    [[nodiscard]] WindowPresentation windowPresentation() override;
    void setTopmostMenu(bool enabled, std::string_view caption = {}) override;
    [[nodiscard]] bool consumeTopmostMenuToggle() override;
    void setDisplayAwake(bool enabled) override;
    [[nodiscard]] bool displayWakeRequested() const override { return displayPowerRequest_ != nullptr; }
    bool updatePresentationSync(bool synchronized) override;

    void pollEvents() const override;
    void recordFileDrop(int count, const char** paths) override;
    std::vector<FileDropEvent> consumeFileDrops() override {
        auto result = std::move(fileDrops_);
        fileDrops_.clear();
        return result;
    }
    void waitEvents() const override;
    void waitEventsTimeout(double timeoutSeconds) const override;
    void requestClose() const override;
    VkSurfaceKHR createSurface(VkInstance instance) const override;

private:
    GLFWwindow* window_ = nullptr;
    const bool background_;
#ifdef _WIN32
    float windowScale_ = 0; // Zero keeps the GLFW fallback when subclassing is unavailable.
#endif
    std::vector<FileDropEvent> fileDrops_;
    struct WindowedPlacement {
        int x = 0, y = 0, width = 0, height = 0;
        int decorated = GLFW_TRUE, resizable = GLFW_TRUE;
        bool maximized = false;
    };
    std::optional<WindowedPlacement> windowedPlacement_;
    WindowResolution resolution_ = WindowResolution::Custom;
    bool topmostMenuEnabled_ = false;
    bool topmostMenuToggle_ = false;
    std::string topmostMenuCaption_;
    bool keepDisplayAwake_ = false;
    void* displayPowerRequest_ = nullptr;
    bool synchronizedPresentation_ = true;
};

std::unique_ptr<HostFrontend> makeGlfwHostFrontend(const HostFrontendConfig& config);

}  // namespace azurerender
