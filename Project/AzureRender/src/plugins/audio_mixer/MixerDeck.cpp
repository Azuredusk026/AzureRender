#include "MixerDeck.hpp"
#include "DeviceMonitor.hpp"
#include "editor/commands/EditContracts.hpp"
#include <algorithm>
#include <cmath>

namespace azurerender::audio_mixer {
void Level::sample(const std::vector<float>& stereo) {
    peak = 0;
    double squares = 0;
    for (const auto sample : stereo) {
        if (!std::isfinite(sample)) throw EditRejection("Invalid audio sample.");
        peak = std::max(peak,std::abs(sample));
        squares += static_cast<double>(sample)*sample;
    }
    rms = stereo.empty() ? 0.F : static_cast<float>(std::sqrt(squares/static_cast<double>(stereo.size())));
    // Fall at 20 dB/s. Only the thin marker is held, never the reported values.
    hold = std::max(peak,hold*std::pow(10.F,-static_cast<float>(stereo.size())/96000.F));
}

void Track::configure(AudioRuntime& runtime, AudioRuntime::Handle target, const MixSettings& settings, float trim) const {
    const auto mix = settings.output(bus);
    runtime.setVoice(target,{mix.pitch,mix.lowPassHz,mix.highPassHz,mix.meter});
    runtime.setVolume(target,trim*game::outputVolume(source.volume,&mix));
}

MixerDeck::MixerDeck() = default;
MixerDeck::~MixerDeck() = default;

bool MixerDeck::active(const Track& track) const { return started_ && engines_[track.bus]->playing(track.handle); }
double MixerDeck::position(const Track& track) const {
    if (!started_) return track.source.start;
    return static_cast<double>(engines_[track.bus]->position(track.handle))/track.format.sampleRate;
}
float MixerDeck::envelope(const Track& track) const {
    return started_ ? engines_[track.bus]->envelope(track.handle) : 0.F;
}

bool MixerDeck::listening() const noexcept { return device_ && device_->active(); }

void MixerDeck::listen(bool enable, bool confirmed) {
    if (!enable) { device_.reset(); return; }
    if (!confirmed) throw EditRejection("Confirm the five-second device preview first.");
    if (!running_ || listening()) throw EditRejection("Start silent playback and wait for any previous device preview to finish.");
    device_.reset();
    device_ = std::make_unique<DeviceMonitor>(*this);
}

void MixerDeck::set(const MixSettings& mix) {
    for (const auto& track : tracks_) track.configure(*engines_[track.bus],track.handle,mix);
    if (device_) device_->apply(*this,mix);
    settings_ = mix;
}

unsigned MixerDeck::add(Source source, std::size_t bus) {
    if (!bus || bus>=buses.size() || tracks_.size()>=24) throw EditRejection("Choose a bus and use up to 24 preview voices.");
    auto& engine = engines_[bus];
    if (!engine) engine = std::make_unique<AudioRuntime>(false);
    const auto handle = engine->load(source.file,source.loop,0);
    try {
        Track track{next_,bus,std::move(source),handle,engine->description(handle)};
        if (!std::isfinite(track.source.start) || track.source.start < 0 || track.source.start >= track.format.duration)
            throw EditRejection("The start offset must be within the AudioClip.");
        track.configure(*engine,handle,settings_);
        if (started_) engine->play(handle,track.source.start);
        tracks_.push_back(std::move(track));
    } catch (...) {
        engine->release(handle);
        throw;
    }
    device_.reset();
    return next_++;
}

void MixerDeck::remove(unsigned id) {
    const auto it = std::find_if(tracks_.begin(),tracks_.end(),[id](const Track& t) { return id == t.id; });
    if (it == tracks_.end()) throw EditRejection("This voice has already been removed.");
    device_.reset();
    const auto bus = it->bus;
    engines_[bus]->release(it->handle);
    tracks_.erase(it);
    if (std::none_of(tracks_.begin(),tracks_.end(),[bus](const auto& t) {return t.bus==bus;})) {
        engines_[bus].reset();
        levels_[bus] = {};
    }
    if (tracks_.empty()) stop();
}

void MixerDeck::clear() {
    stop();
    tracks_.clear();
    for (auto& engine : engines_) engine.reset();
}

void MixerDeck::start() {
    if (tracks_.empty()) throw EditRejection("Add an AudioClip or a scene Audio Source first.");
    if (!started_) {
        try {
            for (const auto& t : tracks_) engines_[t.bus]->play(t.handle,t.source.start);
        } catch (...) {
            stop();
            throw;
        }
        frames_ = 0;
        remainder_ = 0;
        started_ = true;
    }
    running_ = true;
}

void MixerDeck::stop() {
    device_.reset();
    for (const auto& t : tracks_) engines_[t.bus]->stop(t.handle);
    running_ = started_ = false;
    frames_ = 0;
    remainder_ = 0;
    levels_ = {};
}

void MixerDeck::pause() {
    device_.reset();
    running_ = false;  // Offline engines only advance when pull-mixed.
}

void MixerDeck::mix(std::uint32_t frames) {
    std::vector<float> master(static_cast<std::size_t>(frames)*2);
    for (std::size_t bus=1; bus<buses.size(); ++bus) {
        if (!engines_[bus]) continue;
        const auto samples = engines_[bus]->mix(frames);
        levels_[bus].sample(samples);
        for (std::size_t i=0; i<samples.size(); ++i) master[i] += samples[i];
    }
    // Sum time-aligned stereo samples. Opposite phases cancel on the master.
    levels_[0].sample(master);
    frames_ += frames;
    if (std::none_of(tracks_.begin(),tracks_.end(),[this](const auto& t) {return active(t);})) stop();
}

void MixerDeck::step(std::uint32_t frames) {
    if (!frames || frames>12000) throw EditRejection("Choose a step of 1 to 12000 audio frames.");
    start();
    pause();
    mix(frames);
}

void MixerDeck::tick(double seconds) {
    if (device_ && !device_->active()) device_.reset();
    if (!running_ || !std::isfinite(seconds) || seconds <= 0) return;
    const auto due = remainder_ + std::min(seconds,.25)*48000.;
    const auto frames = static_cast<std::uint32_t>(std::floor(due+.5));
    remainder_ = due-frames;
    if (frames) mix(frames);
}
}
