#pragma once

#include <chrono>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace azurerender {

// A host-owned, one-shot wait for the remaining frame budget.
class FramePacingTimer {
public:
    FramePacingTimer() {
#ifdef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
            TIMER_MODIFY_STATE | SYNCHRONIZE);
#endif
    }
    ~FramePacingTimer() {
#ifdef _WIN32
        if (timer_) CloseHandle(timer_);
#endif
    }
    FramePacingTimer(const FramePacingTimer&) = delete;
    FramePacingTimer& operator=(const FramePacingTimer&) = delete;

    void waitFor(std::chrono::duration<double> delay) const {
#ifdef _WIN32
        if (timer_) {
            using Clock = std::chrono::steady_clock;
            using TimerTick = std::chrono::duration<LONGLONG, std::ratio<1, 10000000>>;
            const auto deadline = Clock::now() + std::chrono::ceil<Clock::duration>(delay);
            while (true) {
                const auto remaining = deadline - Clock::now();
                if (remaining <= Clock::duration::zero()) return;
                LARGE_INTEGER due{};
                due.QuadPart = -std::chrono::ceil<TimerTick>(remaining).count();
                if (!SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)
                    || WaitForSingleObject(timer_, INFINITE) != WAIT_OBJECT_0) {
                    std::this_thread::sleep_until(deadline);
                    return;
                }
            }
        }
#endif
        std::this_thread::sleep_for(delay);
    }

private:
#ifdef _WIN32
    HANDLE timer_ = nullptr;
#endif
};

} // namespace azurerender
