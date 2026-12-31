#pragma once
#include "MixSettings.hpp"
#include "runtime/AudioRuntime.hpp"
#include <memory>
#include <vector>

namespace azurerender::audio_mixer {
class DeviceMonitor;

struct Level {
    float peak = 0, rms = 0, hold = 0;
    void sample(const std::vector<float>& stereo);
};

struct Source {
    std::string asset, node;
    std::filesystem::path file;
    bool loop = true;
    float volume = 1;
    double start = 0;
};

struct Track {
    unsigned id = 0;
    std::size_t bus = 0;
    Source source;
    AudioRuntime::Handle handle = 0;
    AudioDescription format;
    void configure(AudioRuntime& runtime, AudioRuntime::Handle target,
                   const MixSettings& settings, float trim = 1) const;
};

// An offline native engine per populated bus exposes post-fader PCM, independently
// of the audio callback. The UI thread owns all transports and sample windows.
class MixerDeck {
public:
    MixerDeck();
    ~MixerDeck();
    const auto& tracks() const noexcept { return tracks_; }
    const auto& levels() const noexcept { return levels_; }
    const auto& settings() const noexcept { return settings_; }
    bool running() const noexcept { return running_; }
    bool paused() const noexcept { return started_ && !running_; }
    bool active(const Track& track) const;
    double position(const Track& track) const;
    float envelope(const Track& track) const;
    std::uint64_t frames() const noexcept { return frames_; }
    bool listening() const noexcept;
    void listen(bool enable, bool confirmed);
    void set(const MixSettings& mix);
    unsigned add(Source source, std::size_t bus);
    void remove(unsigned id);
    void clear();
    void start();
    void stop();
    void pause();
    void step(std::uint32_t frames);
    void tick(double seconds);
private:
    void mix(std::uint32_t frames);
    std::array<std::unique_ptr<AudioRuntime>,buses.size()> engines_;
    std::vector<Track> tracks_;
    std::unique_ptr<DeviceMonitor> device_;
    std::array<Level,buses.size()> levels_{};
    MixSettings settings_;
    std::uint64_t frames_ = 0;
    double remainder_ = 0;
    unsigned next_ = 1;
    bool running_ = false, started_ = false;
};
}
