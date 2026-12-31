#pragma once

#include "app/FramePacingHistory.hpp"
#include "app/FrameStatistics.hpp"

namespace azurerender {
// Each boundary ends one disjoint interval. An attempt that returns early
// contributes to wait totals but does not publish a completed frame.
class CpuFrameTimer final {
public:
    using Clock = std::chrono::steady_clock;
    using Time = Clock::time_point;
    enum class Stage {
        Synchronize, Panels, Ui, Bindings, Screen, Cameras, BeginCommands, Publish, Readback,
        SlotWait, Acquire, Submit, Present, Poll, Snapshot, Scene, Renderer, Record
    };

    CpuFrameTimer(FrameStatistics* history, std::uint64_t frame)
        : CpuFrameTimer(history, frame, history ? Clock::now() : Time{}) {}
    CpuFrameTimer(FrameStatistics* history, std::uint64_t frame, Time start)
        : history_(history), start_(start), last_(start) {
        if (!history_) return;
        ++history_->frameAttempts;
        intervals_.frame = frame;
        intervals_.previousWaitMs = history_->waitsMs();
    }

    CpuFrameTimer(const CpuFrameTimer&) = delete;
    CpuFrameTimer& operator=(const CpuFrameTimer&) = delete;

    void end(Stage stage) {
        if (history_) end(stage, Clock::now());
    }

    void end(Stage stage, Time now) {
        if (!history_) return;
        const auto span = now - last_;
        last_ = now;
        const double ms = std::chrono::duration<double, std::milli>(span).count();
        if (stage == Stage::Synchronize)
            history_->preloadMs = history_->rendererCommitMs = history_->rendererFallbackMs = 0;
        switch (stage) {
        case Stage::SlotWait: history_->frameSlotWaitMilliseconds += ms; break;
        case Stage::Acquire: history_->acquireMilliseconds += ms; break;
        case Stage::Submit: history_->submitMilliseconds += ms; break;
        case Stage::Present: history_->presentMilliseconds += ms; break;
        case Stage::Poll: intervals_.poll = span; break;
        case Stage::Snapshot: intervals_.snapshot = span; break;
        case Stage::Scene: intervals_.scene = span; break;
        case Stage::Renderer: intervals_.renderer = span; break;
        case Stage::Record: intervals_.recording = span; break;
        default:
            static_assert(static_cast<unsigned>(Stage::Readback) + 2 == CpuFrameIntervals::hostColumns.size());
            intervals_.host.at(static_cast<unsigned>(stage)) += ms;
            break;
        }
    }

    void presented(FramePacingHistory& pacing, bool success) {
        if (!history_) return;
        end(Stage::Present);
        pacing.presented(intervals_.frame, last_, success);
    }

    CpuFrameCost complete(bool committed, double commitMs, FrameStatistics::SceneTimes scene,
                          const std::vector<double>* physics, Time now = Clock::now()) {
        if (!history_) return {};
        intervals_.total = now - start_;
        intervals_.committed = committed;
        intervals_.commitMs = commitMs;
        auto& sink = *history_;
        history_ = nullptr;
        return sink.completed(intervals_, scene, physics);
    }

private:
    FrameStatistics* history_;
    Time start_, last_;
    CpuFrameIntervals intervals_{};
};
} // namespace azurerender
