#pragma once

#include <cstddef>
#include <deque>
#include <exception>
#include <future>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace azurerender {

// Owned by one capture session. The render thread submits independent files
// and publishes only after finish(). Workers own their pixel copies and paths,
// never the render device or readback lease.
class CaptureWriteQueue final {
public:
    static constexpr unsigned writerCount(const char* setting) noexcept {
        const std::string_view value = setting ? setting : "";
        return value.size() == 1 && value.front() >= '1' && value.front() <= '4'
            ? static_cast<unsigned>(value.front() - '0') : 1;
    }

    explicit CaptureWriteQueue(unsigned writers = 1, std::size_t bytes = 128 * 1024 * 1024)
        : writers_(writers), limit_(bytes) {
        if (!writers || writers > 4 || !bytes) throw std::invalid_argument("Invalid capture queue limits");
    }

    CaptureWriteQueue(const CaptureWriteQueue&) = delete;
    CaptureWriteQueue& operator=(const CaptureWriteQueue&) = delete;

    ~CaptureWriteQueue() { drain(); }

    template<class F>
    void submit(std::size_t bytes, F&& write) {
        if (!bytes) throw std::invalid_argument("Empty capture frame");
        // A single frame larger than the queue budget is encoded alone.
        while (!pending_.empty() && (pending_.size() >= writers_ || bytes > limit_ || held_ > limit_ - bytes)) {
            pop();
            if (failure_) break;
        }
        if (failure_) finish();
        try {
            pending_.push_back({std::async(std::launch::async, std::forward<F>(write)), bytes});
            held_ += bytes;
        } catch (...) {
            failure_ = std::current_exception();
            finish();
        }
    }

    void finish() {
        drain();
        if (failure_) std::rethrow_exception(failure_);
    }

    bool pending() const noexcept { return !pending_.empty(); }
    bool complete() const noexcept { return !pending() && !failure_; }
    std::size_t heldBytes() const noexcept { return held_; }

private:
    struct Frame {
        std::future<void> work;
        std::size_t bytes;
    };

    void pop() noexcept {
        auto& frame = pending_.front();
        try { frame.work.get(); }
        catch (...) { if (!failure_) failure_ = std::current_exception(); }
        held_ -= frame.bytes;
        pending_.pop_front();
    }

    void drain() noexcept {
        while (pending()) pop();
    }

    const unsigned writers_;
    const std::size_t limit_;
    std::deque<Frame> pending_;
    std::size_t held_ = 0;
    std::exception_ptr failure_;
};

} // namespace azurerender
