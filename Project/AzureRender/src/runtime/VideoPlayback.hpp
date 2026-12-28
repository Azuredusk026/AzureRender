#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace azurerender {
// The decoder owns all platform objects on its worker. The UI thread consumes
// timestamped RGBA frames. No renderer pointer crosses the thread boundary.
class VideoPlayback {
public:
    struct Frame {
        int width = 0, height = 0;
        double timestamp = 0, duration = 0;
        std::vector<std::uint8_t> pixels;
    };
    explicit VideoPlayback(const std::filesystem::path& file);
    ~VideoPlayback();
    VideoPlayback(const VideoPlayback&) = delete;
    VideoPlayback& operator=(const VideoPlayback&) = delete;
    void pause(bool value);
    std::optional<Frame> update(double delta);
    std::string state() const;
    std::string error() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
