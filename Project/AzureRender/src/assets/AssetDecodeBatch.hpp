#pragma once
#include <algorithm>
#include <atomic>
#include <exception>
#include <future>
#include <thread>
#include <vector>

namespace azurerender::detail {
// Each invocation owns one output slot. The caller publishes results in source
// order only after all readers have joined, including on cancellation.
inline std::size_t decodeConcurrency(std::size_t limit) {
    return std::clamp<std::size_t>(std::thread::hardware_concurrency() / 2, 1, limit);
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
