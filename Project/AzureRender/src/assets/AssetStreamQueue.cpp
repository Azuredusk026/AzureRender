#include "assets/AssetStreamQueue.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>

namespace azurerender {
struct AssetStreamQueue::State {
    struct Job {
        std::size_t size, unit;
        Decode decode;
        Upload upload;
        std::vector<std::uint8_t> pixels;
        std::exception_ptr error;
        std::size_t offset = 0;
        bool ready = false;
    };
    const Limits limits;
    const std::thread::id owner = std::this_thread::get_id();
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Job> jobs;
    std::vector<std::thread> workers;
    std::size_t issued = 0, reserved = 0, peak = 0;
    bool stopping = false, pumping = false;
    std::exception_ptr failure;

    explicit State(Limits value) : limits(value) {
        if (!limits.workers || limits.workers > 8 || !limits.jobs || !limits.frameBytes || !limits.decodedBytes)
            throw std::invalid_argument("Invalid asset stream limits");
    }
    ~State() {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        changed.notify_all();
        for (auto& worker : workers) worker.join();
    }
    void checkOwner() const {
        if (std::this_thread::get_id() != owner || pumping)
            throw std::logic_error("Asset streaming requires a non-reentrant owner");
        if (failure) std::rethrow_exception(failure);
    }

    void work() {
        for (;;) {
            std::unique_lock<std::mutex> lock(mutex);
            changed.wait(lock, [&] {
                return stopping || (issued < jobs.size() && jobs[issued].size <= limits.decodedBytes - reserved);
            });
            if (stopping) return;
            // End insertions and front removals preserve all other references.
            auto& job = jobs[issued++];
            reserved += job.size;
            peak = std::max(peak, reserved);
            lock.unlock();
            try {
                job.pixels = job.decode();
                if (job.pixels.size() != job.size)
                    throw std::runtime_error("Asset decode size does not match its reservation");
            } catch (...) {
                job.error = std::current_exception();
            }
            job.decode = {};
            lock.lock();
            job.ready = true;
        }
    }
};

AssetStreamQueue::AssetStreamQueue(Limits limits) : state_(std::make_unique<State>(limits)) {
    for (std::size_t i = 0; i < limits.workers; ++i)
        state_->workers.emplace_back([s = state_.get()] { s->work(); });
}
AssetStreamQueue::~AssetStreamQueue() = default;

void AssetStreamQueue::enqueue(std::size_t bytes, std::size_t unit, Decode decode, Upload upload) {
    auto& s = *state_;
    s.checkOwner();
    if (!decode || !upload || !bytes || !unit || bytes % unit || bytes > s.limits.decodedBytes ||
        unit > s.limits.frameBytes)
        throw std::invalid_argument("Invalid asset stream request");
    {
        const std::lock_guard<std::mutex> lock(s.mutex);
        if (s.jobs.size() >= s.limits.jobs) throw std::length_error("Asset stream queue is full");
        s.jobs.push_back({bytes, unit, std::move(decode), std::move(upload)});
    }
    s.changed.notify_one();
}

std::size_t AssetStreamQueue::pump() {
    auto& s = *state_;
    s.checkOwner();
    s.pumping = true;
    std::size_t remaining = s.limits.frameBytes;
    try {
        while (remaining) {
            std::unique_lock<std::mutex> lock(s.mutex);
            if (s.jobs.empty() || !s.jobs.front().ready) break;
            auto& job = s.jobs.front();
            if (job.error) std::rethrow_exception(job.error);
            const auto bytes = std::min(job.size - job.offset, remaining / job.unit * job.unit);
            if (!bytes) break;
            lock.unlock();
            job.upload({job.pixels.data() + job.offset, job.offset, bytes, job.size});
            remaining -= bytes;
            job.offset += bytes;
            if (job.offset != job.size) break;
            lock.lock();
            s.reserved -= job.size;
            --s.issued;
            s.jobs.pop_front();
            lock.unlock();
            s.changed.notify_all();
        }
    } catch (...) {
        s.failure = std::current_exception();
        s.pumping = false;
        throw;
    }
    s.pumping = false;
    return s.limits.frameBytes - remaining;
}

bool AssetStreamQueue::empty() const {
    state_->checkOwner();
    const std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->jobs.empty();
}
std::size_t AssetStreamQueue::peakDecodedBytes() const {
    state_->checkOwner();
    const std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->peak;
}
} // namespace azurerender
