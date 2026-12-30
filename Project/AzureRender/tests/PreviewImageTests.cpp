#include "ui/PreviewImage.hpp"
#include <imgui_internal.h>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

using azurerender::ui::PreviewImage;

namespace {
void require(bool value, const char* error) {
    if (!value) throw std::runtime_error(error);
}

PreviewImage::State wait(PreviewImage& view, const std::string& key) {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < limit) {
        const auto state = view.request(key);
        if (state != PreviewImage::State::Loading) return state;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    throw std::runtime_error("Preview decoding timed out");
}

void check() {
    auto& textures = ImGui::GetCurrentContext()->UserTextures;
    require(textures.empty(), "Expected a fresh context");
    {
        PreviewImage view(true);
        const auto caller = std::this_thread::get_id();
        view.request("first", [caller] {
            require(std::this_thread::get_id() != caller, "Preview must load off the UI thread");
            return PreviewImage::Source{1, 1, {128, 0, 255, 255}};
        });
        require(wait(view, "first") == PreviewImage::State::Ready && textures.Size == 1, "Missing preview");
        auto* texture = textures[0];
        const auto* pixel = static_cast<const unsigned char*>(texture->GetPixels());
        require(pixel[0] == 55 && pixel[2] == 255 && pixel[3] == 255, "Wrong sRGB output");
        require(view.request("first", []() -> PreviewImage::Source { throw std::runtime_error("unexpected"); })
                == PreviewImage::State::Ready, "Same key must reuse the texture");
        texture->SetStatus(ImTextureStatus_OK);
        view.request("obsolete", [] { return PreviewImage::Source{1, 1, {0, 0, 0, 255}}; });
        view.request("new", [] { return PreviewImage::Source{960, 540, std::vector<std::uint8_t>(960 * 540 * 4, 255)}; });
        require(wait(view, "new") == PreviewImage::State::Ready && textures.Size == 1 &&
                textures[0] == texture && texture->Status == ImTextureStatus_WantUpdates &&
                texture->Width == 480 && texture->Height == 270 && pixel[0] == 255, "Stale or unbounded preview");
        // A slider can submit new values faster than its worker can finish.
        // Show the completed frame while the latest one is still in flight.
        std::promise<void> gate;
        auto release = gate.get_future().share();
        view.request("drag-a", [] { return PreviewImage::Source{1, 1, {0, 255, 0, 255}}; }, "asset");
        view.request("drag-b", [release] {
            release.wait_for(std::chrono::seconds(5));
            return PreviewImage::Source{1, 1, {255, 0, 0, 255}};
        }, "asset");
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (pixel[0] && std::chrono::steady_clock::now() < limit) {
            view.request("drag-b");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        gate.set_value();
        require(pixel[0] == 0 && pixel[1] == 255, "Continuous preview stalled");
        require(wait(view, "drag-b") == PreviewImage::State::Ready && pixel[0] == 255 && pixel[1] == 0,
                "Last slider value missing");
        view.request("bad", [] { return PreviewImage::Source{3, 1, {255}}; });
        require(wait(view, "bad") == PreviewImage::State::Failed, "Invalid image must not show the previous result");
    }
    require(textures.empty(), "Texture remained registered after viewer destruction");
}
} // namespace

int main() {
    ImGui::CreateContext();
    try {
        check();
        ImGui::DestroyContext();
        std::cout << "Preview worker, sRGB conversion, replacement and cleanup passed\n";
    } catch (const std::exception& error) {
        ImGui::DestroyContext();
        std::cerr << error.what() << '\n';
        return 1;
    }
}
