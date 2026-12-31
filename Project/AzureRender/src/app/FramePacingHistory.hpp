#pragma once

#include <chrono>
#include <cstdint>
#include <deque>

namespace azurerender {
// Presentation return times describe host calls, not display scanout.
// A failed return breaks the interval, including across a resize.
struct FramePacingHistory {
    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;

    unsigned effective = 0;
    std::uint64_t rateChanges = 0, waitFrames = 0;
    double waitMs = 0;
    std::deque<std::uint64_t> returnFrames;
    std::deque<double> intervals;

    void select(unsigned rate) noexcept {
        if (started_ && rate != effective) ++rateChanges;
        effective = rate;
        started_ = true;
    }

    void waited(Clock::duration elapsed) noexcept {
        waitMs += Milliseconds(elapsed).count();
        ++waitFrames;
    }

    void presented(std::uint64_t frame, Clock::time_point now, bool success) {
        if (success && previousValid_) {
            if (intervals.size() == 8192) {
                returnFrames.pop_front();
                intervals.pop_front();
            }
            returnFrames.push_back(frame);
            intervals.push_back(Milliseconds(now - previous_).count());
        }
        previousValid_ = success;
        previous_ = now;
    }

private:
    bool started_ = false, previousValid_ = false;
    Clock::time_point previous_{};
};
} // namespace azurerender
