#pragma once

#include "render/RecordingMetrics.hpp"
#include "render/RenderFrameContext.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace azurerender {
// CPU measurements exclude the acquisition, queue, present and fence waits.
// The intervals are measured by the host at the corresponding API boundaries.
struct CpuFrameIntervals {
    using Duration = std::chrono::steady_clock::duration;
    Duration total, poll, snapshot, scene, renderer, recording;
    double previousWaitMs, commitMs;
    bool committed;
    // Durations within the "other" group. The final column is the time
    // between the last recorded phase and publication of the CPU sample.
    static constexpr std::array<const char*, 10> hostColumns{
        "synchronize", "panels", "ui", "bindings", "screen", "cameras",
        "beginCommands", "publish", "readback", "finish"};
    using HostTimes = std::array<double, hostColumns.size()>;
    HostTimes host{};
    std::uint64_t frame = 0;
};

struct CpuFrameCost {
    double workMs, waitMs;
};

struct FrameStatistics {
    using SceneTimes = std::array<double, 7>;
    static constexpr std::size_t capacity = 8192;
    std::uint64_t indirectDrawCalls = 0;
    std::uint64_t instances = 0;
    std::uint64_t visibleInstances = 0;
    double recordingMilliseconds = 0.0;
    double graphPreparationMilliseconds = 0.0;
    double workerWaitMilliseconds = 0.0;
    double graphExecutionMilliseconds = 0.0;
    std::uint64_t frameAttempts = 0;
    std::uint64_t completedCpuFrames = 0;
    double frameSlotWaitMilliseconds = 0.0;
    double acquireMilliseconds = 0.0;
    double submitMilliseconds = 0.0;
    double presentMilliseconds = 0.0;
    double cpuFrameMilliseconds = 0.0;
    std::deque<double> workSamplesMs, totalSamplesMs, waitSamplesMs, physicsSamplesMs;
    std::deque<std::size_t> physicsStepCounts;
    // Kept in lockstep with workSamplesMs, including the rolling eviction.
    std::deque<std::array<double, 6>> workStagesMs;
    std::deque<CpuFrameIntervals::HostTimes> hostTimesMs;
    std::deque<std::uint64_t> frameNumbers;
    std::deque<SceneTimes> sceneFrameTimesMs;
    std::deque<std::array<double, 5>> levelPollTimesMs;
    double preloadMs = 0, rendererCommitMs = 0, rendererFallbackMs = 0;
    std::uint64_t workerRecordedPasses = 0;
    std::uint64_t workerRecordedChunks = 0;
    std::uint64_t frames = 0;
    std::uint64_t drawCalls = 0;
    std::uint64_t descriptorSetBinds = 0;
    std::uint64_t pipelineBinds = 0;
    std::uint64_t pushConstantUpdates = 0;

    void recorded(const ViewRecordingMetrics& metrics, const SceneSubmissionCounters& counters) noexcept {
        graphPreparationMilliseconds += metrics.preparationMilliseconds;
        workerWaitMilliseconds += metrics.workerMilliseconds;
        graphExecutionMilliseconds += metrics.executionMilliseconds;
        ++frames;
        instances += counters.instances;
        indirectDrawCalls += counters.indirectDrawCalls;
        visibleInstances += counters.visibleInstances;
        recordingMilliseconds += metrics.recordingMilliseconds;
        workerRecordedPasses += metrics.workerPasses;
        workerRecordedChunks += metrics.workerChunks;
        drawCalls += counters.drawCalls;
        descriptorSetBinds += counters.descriptorSetBinds;
        pipelineBinds += counters.pipelineBinds;
        pushConstantUpdates += counters.pushConstantUpdates;
    }

    double waitsMs() const noexcept {
        return frameSlotWaitMilliseconds + acquireMilliseconds + submitMilliseconds + presentMilliseconds;
    }

    // Keep each history column, including the variable-rate physics samples,
    // synchronized with its completed CPU frame. Totals cover the entire run.
    CpuFrameCost completed(const CpuFrameIntervals& elapsed, SceneTimes sceneTimes,
                            const std::vector<double>* physics) {
        if (workSamplesMs.size() == capacity) evict();
        const auto ms = [](auto span) { return std::chrono::duration<double, std::milli>(span).count(); };
        const auto total = ms(elapsed.total);
        const double wait = waitsMs() - elapsed.previousWaitMs;
        const double work = std::max(0.0, total - wait);
        ++completedCpuFrames;
        cpuFrameMilliseconds += total;
        totalSamplesMs.push_back(total);
        waitSamplesMs.push_back(wait);
        workSamplesMs.push_back(work);

        const double poll = ms(elapsed.poll);
        const double snapshot = ms(elapsed.snapshot);
        const double scene = ms(elapsed.scene);
        const double renderer = ms(elapsed.renderer);
        const double record = ms(elapsed.recording);
        const double other = work - (poll + snapshot + scene + renderer + record);
        workStagesMs.push_back({poll, snapshot, scene, renderer, record, other});
        auto host = elapsed.host;
        double tail = other;
        for (std::size_t i = 0; i + 1 < host.size(); ++i) tail -= host[i];
        host.back() = std::max(0.0, tail);
        hostTimesMs.push_back(host);
        frameNumbers.push_back(elapsed.frame);
        const double prepare = elapsed.committed ? rendererCommitMs : 0;
        const double fallback = elapsed.committed ? rendererFallbackMs : 0;
        levelPollTimesMs.push_back({preloadMs, elapsed.commitMs - prepare, prepare - fallback,
                                     fallback, poll - elapsed.commitMs - preloadMs});
        double remainder = scene;
        for (std::size_t i = 0; i + 1 < sceneTimes.size(); ++i) remainder -= sceneTimes[i];
        sceneTimes.back() = std::max(0.0, remainder);
        sceneFrameTimesMs.push_back(sceneTimes);
        physicsStepCounts.push_back(physics ? physics->size() : 0);
        if (physics)
            for (double sample : *physics) physicsSamplesMs.push_back(sample);
        return {work, wait};
    }

private:
    void evict() {
        for (std::size_t n = physicsStepCounts.front(); n; --n) physicsSamplesMs.pop_front();
        physicsStepCounts.pop_front();
        workSamplesMs.pop_front();
        totalSamplesMs.pop_front();
        waitSamplesMs.pop_front();
        workStagesMs.pop_front();
        hostTimesMs.pop_front();
        frameNumbers.pop_front();
        sceneFrameTimesMs.pop_front();
        levelPollTimesMs.pop_front();
    }
};
} // namespace azurerender
