#pragma once

#include "render/RecordingWorkerPool.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace azurerender {

class FrameTaskScheduler final {
public:
    using Task = std::function<void()>;
    using WorkerTask = RecordingWorkerPool::Task;
    void add(std::uint32_t order, Task task) {
        addWorkerTask(order, [task = std::move(task)](std::size_t) { task(); });
    }
    void addWorkerTask(std::uint32_t order, WorkerTask task) {
        tasks_.push_back({order, std::move(task)});
    }
    // Take the batch before running user code. A failed task cancels the
    // remainder, and anything added by a callback belongs to the next batch.
    void runDeterministic() {
        auto batch = std::exchange(tasks_, {});
        std::stable_sort(batch.begin(), batch.end(), [](const Entry& a, const Entry& b) {
            return a.order < b.order;
        });
        for (auto& entry : batch) entry.task(0);
    }
    // Tasks must read immutable input and write disjoint output. Submission
    // ordering belongs to the caller after every recording task has joined.
    void runParallel(std::size_t workerCount) {
        if (tasks_.empty()) return;
        std::vector<WorkerTask> batch;
        batch.reserve(tasks_.size());
        for (auto& entry : tasks_) batch.push_back(std::move(entry.task));
        tasks_.clear();
        RecordingWorkerPool workers(std::clamp(workerCount, std::size_t{1}, batch.size()));
        workers.run(std::move(batch));
    }
private:
    struct Entry { std::uint32_t order; WorkerTask task; };
    std::vector<Entry> tasks_;
};

}  // namespace azurerender
