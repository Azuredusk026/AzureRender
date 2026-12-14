#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <future>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace azurerender::detail {
// Each invocation owns one output slot. The caller publishes results in source
// order only after all readers have joined, including on cancellation.
inline std::size_t decodeConcurrency(std::size_t limit) {
    return std::clamp<std::size_t>(std::thread::hardware_concurrency() / 2, 1, limit);
}

inline bool useDecodeWindow() {
    const auto* value = std::getenv("AZURERENDER_DECODE_WINDOW");
    return value && std::strcmp(value, "1") == 0;
}

// The owner consumes in source order. A reserved portion of the same bounded
// window lets late resources start while earlier results are being published.
template<class Decode, class Publish>
void decodeAssetWindow(std::size_t count, std::size_t workers, std::size_t tail,
                       const Decode& decode, const Publish& publish) {
    if (workers < 2 || count <= workers) {
        for (std::size_t i = 0; i < count; ++i) publish(i, decode(i));
        return;
    }
    const auto capacity = std::min(count, workers * 4);
    tail = std::min(tail, capacity / 2);
    const auto forward = capacity - tail;
    const auto slotFor = [&](std::size_t i) {
        return i < count - tail ? i % forward : forward + (count - 1 - i);
    };
    struct Slot {
        std::optional<decltype(decode(std::size_t{}))> result;
        std::exception_ptr error;
        bool ready = false;
    };
    std::vector<Slot> slots(capacity);
    std::mutex mutex;
    std::condition_variable changed;
    std::size_t issued = 0, consumed = 0;
    bool stop = false;
    const auto work = [&] {
        for (;;) {
            std::unique_lock lock(mutex);
            changed.wait(lock, [&] { return stop || issued == count || issued < consumed + capacity; });
            if (stop || issued == count) return;
            const auto ticket = issued++;
            const auto i = ticket >= 2 * tail ? ticket - tail
                : (ticket % 2 == 0 ? count - 1 - ticket / 2 : ticket / 2);
            auto& slot = slots[slotFor(i)];
            lock.unlock();
            try { slot.result.emplace(decode(i)); }
            catch (...) { slot.error = std::current_exception(); }
            lock.lock();
            slot.ready = true;
            lock.unlock();
            changed.notify_all();
        }
    };
    std::vector<std::thread> threads;
    threads.reserve(workers);
    std::exception_ptr failure;
    try {
        for (std::size_t i = 0; i < workers; ++i) {
            try { threads.emplace_back(work); }
            catch (const std::system_error&) { break; }
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (threads.empty()) { publish(i, decode(i)); continue; }
            auto& slot = slots[slotFor(i)];
            std::unique_lock lock(mutex);
            changed.wait(lock, [&] { return slot.ready; });
            lock.unlock();
            if (slot.error) std::rethrow_exception(slot.error);
            publish(i, std::move(*slot.result));
            slot.result.reset();
            lock.lock();
            slot.ready = false;
            ++consumed;
            lock.unlock();
            changed.notify_all();
        }
    } catch (...) { failure = std::current_exception(); }
    {
        std::lock_guard lock(mutex);
        stop = true;
    }
    changed.notify_all();
    for (auto& thread : threads) thread.join();
    if (failure) std::rethrow_exception(failure);
}

template<class Decode>
void decodeAssetBatch(std::size_t count, std::size_t workers, const Decode& decode) {
    std::vector<std::exception_ptr> errors(count);
    std::atomic_size_t next{0};
    const auto consume = [&] {
        for (;;) {
            const auto i = next.fetch_add(1, std::memory_order_relaxed);
            if (i >= count) return;
            try { decode(i); }
            catch (...) { errors[i] = std::current_exception(); return; }
        }
    };
    std::vector<std::future<void>> pending;
    for (std::size_t i = 1; i < std::min(workers, count); ++i) {
        try { pending.push_back(std::async(std::launch::async, consume)); }
        catch (const std::system_error&) { break; }
    }
    consume();
    for (auto& worker : pending) worker.get();
    for (const auto& error : errors)
        if (error) std::rethrow_exception(error);
}
} // namespace azurerender::detail
