#pragma once

#include "platform/FileDropEvent.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct GLFWwindow;

namespace azurerender {

enum class WindowMode { Windowed, Borderless };
enum class WindowResolution { HD, HDPlus, FullHD, Custom };

struct WindowPresentation {
    WindowMode mode;
    WindowResolution resolution;
    bool alwaysOnTop;
};

struct HostFrontendConfig {
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    std::string title = "AzureRender";
    bool resizable = true;
    bool visible = true;
    bool decorated = true;
    void* userPointer = nullptr;
    void (*framebufferSizeCallback)(GLFWwindow*, int, int) = nullptr;
    void (*keyCallback)(GLFWwindow*, int, int, int, int) = nullptr;
    void (*scrollCallback)(GLFWwindow*, double, double) = nullptr;
    void (*dropCallback)(GLFWwindow*, int, const char**) = nullptr;
    bool background = false;
};

struct HostPointerState {
    double x = 0;
    double y = 0;
    int width = 1;
    int height = 1;
    bool focused = false;
    bool leftDown = false;
    bool captured = false;
};

class HostFrontend {
public:
    virtual ~HostFrontend() = default;

    [[nodiscard]] virtual GLFWwindow* nativeHandle() const = 0;
    [[nodiscard]] virtual HostPointerState pointerState() const = 0;
    [[nodiscard]] virtual float contentScale() const = 0;
    [[nodiscard]] virtual bool keyDown(int key) const = 0;
    virtual void setCursorCaptured(bool captured) const = 0;
    [[nodiscard]] virtual bool shouldClose() const = 0;
    virtual void cancelCloseRequest() const = 0;
    [[nodiscard]] virtual bool isForeground() const = 0;
    [[nodiscard]] virtual double timeSeconds() const = 0;
    [[nodiscard]] virtual std::pair<int, int> framebufferSize() const = 0;
    [[nodiscard]] virtual std::vector<const char*> requiredVulkanExtensions() const = 0;
    virtual void applyWindowPresentation(WindowMode mode, WindowResolution resolution, bool alwaysOnTop) = 0;
    [[nodiscard]] virtual WindowPresentation windowPresentation() = 0;
    virtual void setTopmostMenu(bool enabled, std::string_view caption = {}) = 0;
    [[nodiscard]] virtual bool consumeTopmostMenuToggle() = 0;
    virtual void setDisplayAwake(bool enabled) = 0;
    [[nodiscard]] virtual bool displayWakeRequested() const = 0;
    virtual bool updatePresentationSync(bool synchronized) = 0;
    virtual void pollEvents() const = 0;
    virtual void recordFileDrop(int count, const char** paths) = 0;
    virtual std::vector<FileDropEvent> consumeFileDrops() = 0;
    virtual void waitEvents() const = 0;
    virtual void waitEventsTimeout(double timeoutSeconds) const = 0;
    virtual void requestClose() const = 0;
    virtual VkSurfaceKHR createSurface(VkInstance instance) const = 0;
};

using HostFrontendFactory = std::function<std::unique_ptr<HostFrontend>(const HostFrontendConfig&)>;

} // namespace azurerender
