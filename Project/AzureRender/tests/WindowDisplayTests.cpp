#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define GLFW_EXPOSE_NATIVE_WIN32
#include <windows.h>
#include <commctrl.h>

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

#ifdef GLFW_MOUSE_PASSTHROUGH
LRESULT CALLBACK countChanges(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    if (msg == WM_STYLECHANGING && static_cast<int>(wp) == GWL_EXSTYLE)
        ++*reinterpret_cast<int*>(data);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, countChanges, id);
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void checkMouseStyle(HWND hwnd, GLFWwindow* window) {
    int changes = 0;
    require(SetWindowSubclass(hwnd, countChanges, 11, reinterpret_cast<DWORD_PTR>(&changes)) != FALSE,
            "Style observer");
    ImGui_ImplGlfw_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    const int idle = changes;
    auto* viewport = ImGui::GetMainViewport();
    const auto flags = viewport->Flags;
    viewport->Flags |= ImGuiViewportFlags_NoInputs;
    ImGui_ImplGlfw_NewFrame();
    const int disabled = changes;
    const bool passthrough = glfwGetWindowAttrib(window, GLFW_MOUSE_PASSTHROUGH) == GLFW_TRUE;
    ImGui_ImplGlfw_NewFrame();
    const int unchanged = changes;
    viewport->Flags = flags;
    ImGui_ImplGlfw_NewFrame();
    require(RemoveWindowSubclass(hwnd, countChanges, 11) != FALSE, "Remove style observer");
    require(idle == 0 && disabled == unchanged, "Unchanged mouse style rewritten");
    require(passthrough && disabled > 0 && changes > disabled &&
            glfwGetWindowAttrib(window, GLFW_MOUSE_PASSTHROUGH) == GLFW_FALSE, "Mouse passthrough transition");
}
#endif

void checkQueue(azurerender::HostFrontend& host) {
    auto* win = host.nativeHandle();
    HWND hwnd = glfwGetWin32Window(win);
    host.pollEvents();
    host.pollEvents();
    // Post only to this hidden window. Avoid actual cursor or global keyboard changes.
    constexpr LPARAM scan = 0x1e0001;
    require(PostMessageW(hwnd, WM_KEYDOWN, 'A', scan) != FALSE, "Post key");
    host.pollEvents();
    require(host.keyDown(GLFW_KEY_A), "Queued press");
    require(PostMessageW(hwnd, WM_KEYUP, 'A', scan | 0xc0000000U) != FALSE, "Post key release");
    host.pollEvents();
    require(!host.keyDown(GLFW_KEY_A), "Queued release");
    glfwSetInputMode(win, GLFW_STICKY_KEYS, GLFW_TRUE);
    require(PostMessageW(hwnd, WM_KEYDOWN, 'A', scan) && PostMessageW(hwnd, WM_KEYUP, 'A', scan | 0xc0000000U),
            "Post sticky key pair");
    host.pollEvents();
    host.pollEvents();
    require(host.keyDown(GLFW_KEY_A) && !host.keyDown(GLFW_KEY_A), "Sticky event was consumed");
    glfwSetInputMode(win, GLFW_STICKY_KEYS, GLFW_FALSE);
    require(PostMessageW(hwnd, WM_CLOSE, 0, 0) != FALSE, "Post close");
    host.pollEvents();
    require(host.shouldClose(), "Queued close");
    host.cancelCloseRequest();
    require(!host.shouldClose(), "Cancel close");
}

void checkCursorEvents(azurerender::HostFrontend& host) {
    HWND hwnd = glfwGetWin32Window(host.nativeHandle());
    auto& io = ImGui::GetIO();
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    io.Fonts->SetTexID(1);
    io.ConfigInputTrickleEventQueue = false;
    // Deliver one transition per frame. TrackMouseEvent posts its own leave
    // when the OS cursor is outside this invisible window.
    auto tick = [&] {
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImGui::EndFrame();
    };
    auto move = [&](int x, int y) {
        SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(x, y));
        tick();
        require(io.MousePos.x == x && io.MousePos.y == y, "Move or re-entry lost");
    };
    move(67, 43);
    SendMessageW(hwnd, WM_MOUSELEAVE, 0, 0);
    tick();
    tick();
    require(!ImGui::IsMousePosValid(&io.MousePos), "Stale pointer after leaving");
    move(92, 41);
    tick();
    require(io.MousePos.x == 92 && io.MousePos.y == 41, "Stationary pointer lost");
}

void checkDisplay(azurerender::HostFrontend& host) {
    const auto window = host.nativeHandle();
    auto hwnd = glfwGetWin32Window(window);
    float scale = 0;
    glfwGetWindowContentScale(window, &scale, nullptr);
    require(scale > 0 && std::abs(host.contentScale() - scale) < .001F, "Initial DPI");

    // The request belongs to the presentation session, independently of scene content.
    host.setDisplayAwake(true);
    host.setDisplayAwake(true);
    host.setDisplayAwake(false);
    host.setDisplayAwake(false);

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    require(ImGui_ImplGlfw_InitForVulkan(window, true), "GLFW backend initialization");
    auto& monitors = ImGui::GetPlatformIO().Monitors;
    ImGui_ImplGlfw_NewFrame();
    require(!monitors.empty(), "Initial monitor enumeration");

#ifdef GLFW_MOUSE_PASSTHROUGH
    checkMouseStyle(hwnd, window);
#endif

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
    checkCursorEvents(host);
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    notify(static_cast<WORD>(std::lround(scale * 96)));
}
} // namespace

int main() {
    try {
        using azurerender::WindowMode;
        using azurerender::WindowResolution;
        for (bool background : {false, true}) {
            azurerender::HostFrontendConfig config;
            config.visible = background; // Background must override an otherwise visible window.
            if (background) config.background = true;
            config.userPointer = &background;
            auto host = azurerender::makeGlfwHostFrontend(config);
            require(!IsWindowVisible(glfwGetWin32Window(host->nativeHandle())), "Window visible on creation");
            checkDisplay(*host);
            checkQueue(*host);
            require(glfwGetWindowAttrib(host->nativeHandle(), GLFW_FOCUS_ON_SHOW) == !background,
                    "Unexpected focus-on-show policy");
            host->applyWindowPresentation(WindowMode::Windowed, WindowResolution::HD, true);
            require(host->windowPresentation().alwaysOnTop == !background, "Unexpected floating state");
            if (background) {
                host->applyWindowPresentation(WindowMode::Borderless, WindowResolution::Custom, true);
                host->applyWindowPresentation(WindowMode::Windowed, WindowResolution::Custom, true);
                require(!host->windowPresentation().alwaysOnTop, "Background window became topmost after restore");
            }
            require(!IsWindowVisible(glfwGetWin32Window(host->nativeHandle())), "Hidden surface became visible");
            require(glfwGetWindowUserPointer(host->nativeHandle()) == &background, "Lost host user pointer");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
