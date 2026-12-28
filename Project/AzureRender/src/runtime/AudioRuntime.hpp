#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>
#include "assets/audio/AudioCodec.hpp"
namespace azurerender {
class AudioRuntime {
public:
    using Handle = std::uint64_t;
    struct Voice {
        float pitch = 1.F;
        std::uint32_t lowPassHz = 0, highPassHz = 0;
        bool meter = false;
        bool operator==(const Voice& other) const noexcept {
            return pitch == other.pitch && lowPassHz == other.lowPassHz &&
                   highPassHz == other.highPassHz && meter == other.meter;
        }
    };
    explicit AudioRuntime(bool device = true);
    ~AudioRuntime();
    Handle load(const std::filesystem::path& path, bool loop, float volume);
    void play(Handle handle, double startSeconds = 0);
    void stop(Handle handle);
    void setPaused(Handle handle, bool paused);
    void setVolume(Handle handle, float volume, std::uint32_t fadeMs = 0);
    void setVoice(Handle handle, const Voice& voice);
    float envelope(Handle handle) const;
    std::uint64_t position(Handle handle) const;
    void release(Handle handle);
    bool playing(Handle handle) const;
    AudioDescription description(Handle handle) const;
    void pauseAll(bool paused);
    bool hasDevice() const;
    std::vector<float> mix(std::uint32_t frames);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
