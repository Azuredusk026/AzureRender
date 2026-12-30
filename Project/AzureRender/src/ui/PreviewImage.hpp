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
    // A nonempty series keeps intermediate frames visible while dragging
    // controls for the same asset. A different asset never inherits them.
    State request(const std::string& key, Load load = {}, const std::string& series = {});
    bool current(const std::string& key) const { return key == key_; }
    void draw(ImVec2 bounds);
    // Draw after an interactive item, without adding a second hit target.
    // An in-flight refresh can continue displaying the last complete image.
    bool drawAt(ImVec2 origin, ImVec2 extent, float rounding = 0.F, ImVec2 from = {0,0}, ImVec2 to = {1,1});

private:
    static constexpr int width = 480, height = 270;
    static Source reduce(Source original, bool linear);
    void upload(const Source& pixels);
    std::future<Source> pending_;
    Load next_;
    std::string key_, loading_;
    std::string series_, loadingSeries_, visibleSeries_;
    ImTextureData texture_;
    ImVec2 size_{};
    State state_ = State::Failed;
    bool srgbOutput_, registered_ = false;
};

} // namespace azurerender::ui
