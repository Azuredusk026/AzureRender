#include "platform/HeadlessFrontend.hpp"

#include <chrono>
#include <thread>

namespace azurerender {
namespace {

class HeadlessFrontend final : public HostFrontend {
public:
    explicit HeadlessFrontend(const HostFrontendConfig& config)
        : width_(static_cast<int>(config.width)), height_(static_cast<int>(config.height)) {}

    GLFWwindow* nativeHandle() const override { return nullptr; }
    HostPointerState pointerState() const override {
        return {-1, -1, width_, height_, false, false, false};
    }
    float contentScale() const override { return 1; }
    bool keyDown(int) const override { return false; }
    void setCursorCaptured(bool) const override {}
    bool shouldClose() const override { return closed_; }
    void cancelCloseRequest() const override { closed_ = false; }
    bool isForeground() const override { return false; }
    double timeSeconds() const override {
        return std::chrono::duration<double>(Clock::now() - started_).count();
    }
    std::pair<int, int> framebufferSize() const override { return {width_, height_}; }
    std::vector<const char*> requiredVulkanExtensions() const override { return {}; }
    void applyWindowPresentation(WindowMode, WindowResolution, bool) override {}
    WindowPresentation windowPresentation() override {
        return {WindowMode::Windowed, WindowResolution::Custom, false};
    }
    void setTopmostMenu(bool, std::string_view) override {}
    bool consumeTopmostMenuToggle() override { return false; }
    void setDisplayAwake(bool) override {}
    bool displayWakeRequested() const override { return false; }
    bool updatePresentationSync(bool) override { return false; }
    void pollEvents() const override {}
    void recordFileDrop(int, const char**) override {}
    std::vector<FileDropEvent> consumeFileDrops() override { return {}; }
    void waitEvents() const override {}
    void waitEventsTimeout(double seconds) const override {
        std::this_thread::sleep_for(std::chrono::duration<double>(seconds));
    }
    void requestClose() const override { closed_ = true; }
    VkSurfaceKHR createSurface(VkInstance) const override { return VK_NULL_HANDLE; }

private:
    using Clock = std::chrono::steady_clock;
    const Clock::time_point started_ = Clock::now();
    const int width_;
    const int height_;
    mutable bool closed_ = false;
};

} // namespace

std::unique_ptr<HostFrontend> makeHeadlessHostFrontend(const HostFrontendConfig& config) {
    return std::make_unique<HeadlessFrontend>(config);
}

} // namespace azurerender
