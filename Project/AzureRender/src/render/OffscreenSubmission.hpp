#pragma once

#include <cstdint>
#include <stdexcept>

namespace azurerender::detail {

// One candidate per view service. The host may sample a cached texture before
// graph declaration. Such a read owns the candidate even without a new draw.
class OffscreenSubmission final {
public:
    void begin(std::uint64_t serial, std::uint64_t completed) {
        const bool earlyRead = phase_ == Phase::Reading && serial == serial_;
        if (serial <= completed || serial < serial_ ||
            (serial == serial_ && !earlyRead && phase_ != Phase::Canceled))
            throw std::invalid_argument("Render view requires a new serial or a canceled candidate");
        if (!earlyRead) requireAvailable();
        serial_ = serial;
        phase_ = Phase::Declaring;
        read_ = earlyRead;
    }

    void sampled(std::uint64_t serial) {
        if (serial < serial_) throw std::invalid_argument("Stale render view reader");
        if (serial != serial_ || phase_ == Phase::Canceled) {
            requireAvailable();
            serial_ = serial;
            phase_ = Phase::Reading;
        }
        read_ = true;
    }

    void declared(bool drew) noexcept {
        phase_ = drew ? Phase::Drawing : Phase::Cached;
    }

    bool ready(std::uint64_t serial) const noexcept {
        return serial == serial_ &&
               (phase_ == Phase::Reading || phase_ == Phase::Cached || phase_ == Phase::Drawing);
    }

    void submitted() noexcept { phase_ = Phase::Submitted; }
    void canceled() noexcept { phase_ = Phase::Canceled; }

    void complete(std::uint64_t serial) noexcept {
        // Direct readback clients may report completion without a graph.
        if (serial >= serial_ && (phase_ == Phase::Reading || phase_ == Phase::Cached))
            submitted();
    }

private:
    enum class Phase { Reading, Declaring, Drawing, Cached, Submitted, Canceled };
    Phase phase_ = Phase::Submitted;
    std::uint64_t serial_ = 0;
    bool read_ = false;

    void requireAvailable() const {
        if (phase_ == Phase::Reading || phase_ == Phase::Declaring || phase_ == Phase::Drawing ||
            (phase_ == Phase::Cached && read_))
            throw std::logic_error("Render views await submission or cancellation");
    }
};
} // namespace azurerender::detail
