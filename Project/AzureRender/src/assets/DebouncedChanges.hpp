#pragma once

#include <chrono>
#include <stdexcept>
#include <utility>

namespace azurerender {

// Access from one owner at a time. A failed build consumes its input too, so
// another attempt needs an edit. Call rearm() after discarding a stale result.
template<class Snapshot>
class DebouncedChanges final {
public:
    using Clock = std::chrono::steady_clock;
    explicit DebouncedChanges(std::chrono::milliseconds quiet) : quiet_(quiet) {
        if (quiet.count() < 0) throw std::invalid_argument("Negative file debounce interval");
    }
    bool observe(Snapshot next, Clock::time_point now = Clock::now()) {
        if (!initialized_ || !(next == observed_)) {
            observed_ = std::move(next);
            initialized_ = true;
            rearm(now);
        }
        if (!dirty_ || now - changed_ < quiet_) return false;
        dirty_ = false;
        return true;
    }
    void rearm(Clock::time_point now = Clock::now()) noexcept {
        changed_ = now;
        dirty_ = true;
    }
    void baseline(Snapshot initial) {
        observed_ = std::move(initial);
        initialized_ = true;
        dirty_ = false;
    }
    const Snapshot& observed() const noexcept { return observed_; }
    bool dirty() const noexcept { return dirty_; }

private:
    Snapshot observed_{};
    Clock::time_point changed_{};
    std::chrono::milliseconds quiet_;
    bool initialized_ = false, dirty_ = false;
};

} // namespace azurerender
