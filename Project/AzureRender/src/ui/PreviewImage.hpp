#pragma once

#include <imgui.h>
#include <cstdint>
#include <functional>
#include <future>
#include <string>
#include <vector>

namespace azurerender::ui {

// One reusable texture per viewer. Construct with a live ImGui context and
// release after renderer shutdown, before destroying the owning context.
class PreviewImage final {
public:
    struct Source {
        std::uint32_t width = 0, height = 0;
        std::vector<std::uint8_t> rgba;
    };
    enum class State { Loading, Ready, Failed };
    using Load = std::function<Source()>;
    explicit PreviewImage(bool srgbOutput) : srgbOutput_(srgbOutput) {}
    ~PreviewImage();
    PreviewImage(const PreviewImage&) = delete;
    PreviewImage& operator=(const PreviewImage&) = delete;
    // The loader runs off the UI thread. A null loader polls the requested key.
    State request(const std::string& key, Load load = {});
    bool current(const std::string& key) const { return key == key_; }
    void draw(ImVec2 bounds);

private:
    static constexpr int width = 480, height = 270;
    static Source reduce(Source original, bool linear);
    void upload(const Source& pixels);
    std::future<Source> pending_;
    Load next_;
    std::string key_, loading_;
    ImTextureData texture_;
    ImVec2 size_{};
    State state_ = State::Failed;
    bool srgbOutput_, registered_ = false;
};

} // namespace azurerender::ui
