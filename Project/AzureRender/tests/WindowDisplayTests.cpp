#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define GLFW_EXPOSE_NATIVE_WIN32
#include <windows.h>

#include "platform/GlfwFrontend.hpp"
#include <GLFW/glfw3native.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void checkDisplay(azurerender::HostFrontend& host) {
    const auto window = host.nativeHandle();
    auto hwnd = glfwGetWin32Window(window);
    float scale = 0;
    glfwGetWindowContentScale(window, &scale, nullptr);
    require(scale > 0 && std::abs(host.contentScale() - scale) < .001F, "Initial DPI");

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    require(ImGui_ImplGlfw_InitForVulkan(window, true), "GLFW backend initialization");
    auto& monitors = ImGui::GetPlatformIO().Monitors;
    ImGui_ImplGlfw_NewFrame();
    require(!monitors.empty(), "Initial monitor enumeration");

    // Half-pixel sentinel is impossible for a native work area. Detect a re-query
    // without any wall-clock thresholds, including on slow projectors.
    constexpr float sentinel = -1024.5F;
    monitors[0].WorkPos.x = sentinel;
    ImGui_ImplGlfw_NewFrame();
    require(monitors[0].WorkPos.x == sentinel, "The idle frame re-enumerated monitors");
    auto refresh = [&] {
        ImGui_ImplGlfw_NewFrame();
        require(!monitors.empty() && monitors[0].WorkPos.x != sentinel, "Stale monitor list");
        monitors[0].WorkPos.x = sentinel;
    };
    SendMessageW(hwnd, WM_SETTINGCHANGE, SPI_SETWORKAREA, 0);
    refresh();
    SendMessageW(hwnd, WM_DISPLAYCHANGE, 32, MAKELPARAM(1280, 720));
    refresh();
    ImGui_ImplGlfw_MonitorCallback(glfwGetPrimaryMonitor(), GLFW_CONNECTED);
    refresh();

    // Only the hidden test window receives these messages. System DPI stays untouched.
    RECT rect{};
    require(GetWindowRect(hwnd, &rect), "Window rectangle");
    const WORD dpi = scale == 1.75F ? 120 : 168;
    auto notify = [&](WORD value) {
        SendMessageW(hwnd, WM_DPICHANGED, MAKEWPARAM(value, value), reinterpret_cast<LPARAM>(&rect));
        require(std::abs(host.contentScale() - value / 96.F) < .001F, "Stale host DPI");
    };
    notify(dpi);
    refresh();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    notify(static_cast<WORD>(std::lround(scale * 96)));
}
} // namespace

int main() {
    try {
        for (int i = 0; i < 2; ++i) {
            azurerender::HostFrontendConfig config;
            config.visible = false;
            config.userPointer = &i;
            auto host = azurerender::makeGlfwHostFrontend(config);
            checkDisplay(*host);
            require(glfwGetWindowUserPointer(host->nativeHandle()) == &i, "Lost host user pointer");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
