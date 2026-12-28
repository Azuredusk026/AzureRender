#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace azurerender {
// One control thread publishes settings. Only the PCM reader touches the
// filter state. A new play invalidates readings from the preceding callback.
class AudioVoiceProcessor {
    struct Request {
        std::uint16_t low, high;
        std::uint16_t play, meter; // odd meter generations enable the envelope
    };
    struct Reading { std::uint16_t play, meter; float rms; };
    static_assert(std::atomic<Request>::is_always_lock_free && std::atomic<Reading>::is_always_lock_free);
    struct History { float low = 0, dc = 0; };
public:
    AudioVoiceProcessor(std::uint32_t channels, std::uint32_t sampleRate)
        : states_(channels), rate_(float(sampleRate)),
          attack_(-std::expm1(-1.F / (.008F * rate_))), release_(-std::expm1(-1.F / (.055F * rate_))) {}

    void configure(std::uint16_t low, std::uint16_t high, bool meter) noexcept {
        auto request = requested_.load();
        request.low = low;
        request.high = high;
        if ((request.meter & 1U) != unsigned(meter)) ++request.meter;
        requested_.store(request);
    }
    void restart() noexcept {
        auto request = requested_.load();
        ++request.play;
        requested_.store(request);
    }
    float envelope() const noexcept {
        const auto request = requested_.load();
        const auto reading = measured_.load();
        return (request.meter & 1U) && request.play == reading.play && request.meter == reading.meter
            ? reading.rms : 0.F;
    }

    // Source-rate interleaved PCM. Meter after filtering, before gain or
    // spatial mixing. No allocation, mutex or changes on the bypass path.
    void process(float* samples, std::uint64_t frames) noexcept {
        const auto request = requested_.load();
        const bool meter = (request.meter & 1U) != 0;
        if (active_.play != request.play || active_.meter != request.meter) power_ = 0;
        if (active_.low != request.low) low_ = coefficient(request.low);
        if (active_.high != request.high) high_ = coefficient(request.high);
        if (active_.play != request.play || (!request.low && !request.high && (active_.low || active_.high)))
            std::fill(states_.begin(), states_.end(), History{});
        active_ = request;
        if (!meter && !request.low && !request.high) return;
        const float weight = 1.F / float(states_.size());
        for (std::uint64_t i = 0; i < frames; ++i) {
            float power = 0.F;
            for (auto& state : states_) {
                float& pcm = *samples++;
                if (request.high) {
                    state.dc += high_ * (pcm - state.dc);
                    pcm -= state.dc;
                } else state.dc = 0.F;
                if (request.low) {
                    state.low += low_ * (pcm - state.low);
                    pcm = state.low;
                } else state.low = pcm;
                if (meter) power += pcm * pcm;
            }
            if (meter) {
                power *= weight;
                power_ += (power > power_ ? attack_ : release_) * (power - power_);
            }
        }
        if (meter) measured_.store({request.play, request.meter, std::sqrt(std::clamp(power_, 0.F, 1.F))});
    }
private:
    float coefficient(std::uint16_t hz) const noexcept {
        return -std::expm1(-6.283185307F * std::min(.49F, float(hz) / rate_));
    }
    std::atomic<Request> requested_{Request{}};
    std::atomic<Reading> measured_{Reading{}};
    Request active_{};
    std::vector<History> states_;
    float rate_, attack_, release_;
    float power_ = 0, low_ = 0, high_ = 0;
};
} // namespace azurerender
