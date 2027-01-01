#include "DeviceMonitor.hpp"
#include "MixerDeck.hpp"
#include "editor/commands/EditContracts.hpp"
#include <chrono>

namespace azurerender::audio_mixer {
DeviceMonitor::DeviceMonitor(const MixerDeck& deck) {
    if (!device_.hasDevice()) throw EditRejection("Audio device unavailable. Silent playback will continue.");
    for (const auto& track : deck.tracks()) {
        if (!deck.active(track)) { handles_.push_back(0); continue; }
        handles_.push_back(device_.load(track.source.file,track.source.loop,0));
    }
    apply(deck,deck.settings());
    const auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(5);
    for (std::size_t i=0; i<handles_.size(); ++i) {
        if (!handles_[i]) continue;
        const auto& track = deck.tracks()[i];
        const auto cursor = deck.position(track);
        device_.play(handles_[i],cursor < track.format.duration ? cursor : track.source.start);
    }
    watchdog_ = std::thread([this,deadline] {
        std::unique_lock lock(mutex_);
        if (!wake_.wait_until(lock,deadline,[this] { return !active_.load(); })) {
            device_.pauseAll(true);
            active_.store(false);
        }
    });
}

DeviceMonitor::~DeviceMonitor() {
    {
        std::lock_guard lock(mutex_);
        active_.store(false);
    }
    wake_.notify_one();
    watchdog_.join();
}

void DeviceMonitor::apply(const MixerDeck& deck, const MixSettings& mix) {
    std::lock_guard lock(mutex_);
    if (!active_ || handles_.empty()) return;
    // One common trim preserves the ratio between buses, independent of solo.
    const float trim = .08F/static_cast<float>(handles_.size());
    for (std::size_t i=0; i<handles_.size(); ++i)
        if (handles_[i]) deck.tracks().at(i).configure(device_,handles_[i],mix,trim);
}
}
