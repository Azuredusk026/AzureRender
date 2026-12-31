#pragma once
#include "runtime/AudioRuntime.hpp"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace azurerender::audio_mixer {
class MixerDeck;
struct MixSettings;

// The watchdog touches only the device engine. The owner joins it before
// destroying sounds. No session/ImGui objects are accessed off the UI thread.
class DeviceMonitor {
public:
    explicit DeviceMonitor(const MixerDeck&);
    ~DeviceMonitor();
    void apply(const MixerDeck&, const MixSettings&);
    bool active() const noexcept { return active_.load(); }
private:
    std::mutex mutex_;
    std::condition_variable wake_;
    std::atomic<bool> active_{true};
    AudioRuntime device_{true};
    std::vector<AudioRuntime::Handle> handles_;
    std::thread watchdog_;
};
}
