#include "assets/AssetStreamQueue.hpp"
#include "assets/GltfPrewarm.hpp"

#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace azurerender;
using namespace std::chrono_literals;
namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template<class Action>
void rejects(Action action) {
    try { action(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Expected an error");
}
void drain(AssetStreamQueue& queue) {
    const auto until = std::chrono::steady_clock::now() + 5s;
    while (!queue.empty()) {
        require(std::chrono::steady_clock::now() < until, "Asset queue stalled");
        const auto bytes = queue.pump();
        require(bytes <= 13, "Frame exceeded its byte cap");
        if (!bytes) std::this_thread::yield();
    }
}
}

int main(int argc, char** argv) try {
    require(argc == 3, "Expected two glTF mesh paths");
    GltfPrewarm prewarm({argv[1], argv[2], argv[1]});
    const auto wait = [](GltfPrewarm& reader) {
        const auto until = std::chrono::steady_clock::now() + 10s;
        while (!reader.poll()) {
            require(std::chrono::steady_clock::now() < until, "Mesh prewarm stalled");
            std::this_thread::yield();
        }
        return reader.poll();
    };
    require(wait(prewarm)->size() == 2, "Mesh prewarm did not normalize duplicate sources");
    GltfPrewarm missing({std::string(argv[1]) + ".missing"});
    rejects([&] { wait(missing); });
    rejects([&] { missing.poll(); });
    using Slice = AssetStreamQueue::Slice;
    using Bytes = std::vector<std::uint8_t>;
    const AssetStreamQueue::Limits limits{2, 3, 64, 13};
    const auto owner = std::this_thread::get_id();
    std::promise<void> release, second;
    const auto pending = release.get_future().share();
    auto completed = second.get_future();
    std::vector<std::uint8_t> result;
    std::atomic<bool> third{false};
    AssetStreamQueue stream(limits);
    const auto publish = [&](Slice slice) {
        require(owner == std::this_thread::get_id(), "Worker tried to submit GPU data");
        require(slice.bytes && slice.bytes % 4 == 0 && slice.offset % 4 == 0, "Split a texel");
        rejects([&] { stream.pump(); });
        result.insert(result.end(), slice.data, slice.data + slice.bytes);
    };
    stream.enqueue(48, 4, [&] {
        require(owner != std::this_thread::get_id(), "Decode on caller");
        if (pending.wait_for(5s) != std::future_status::ready) throw std::runtime_error("Blocking pump");
        return Bytes(48, 1);
    }, publish);
    stream.enqueue(16, 4, [&] { second.set_value(); return Bytes(16, 2); }, publish);
    stream.enqueue(20, 4, [&] { third = true; return Bytes(20, 3); }, publish);
    require(completed.wait_for(2s) == std::future_status::ready, "Decoders must overlap");
    require(!third && !stream.pump() && result.empty(), "Respect reservations and publication order");
    rejects([&] { stream.enqueue(4, 4, [] { return Bytes(4); }, publish); });
    release.set_value();
    drain(stream);
    Bytes expected(48, 1);
    expected.insert(expected.end(), 16, 2);
    expected.insert(expected.end(), 20, 3);
    require(result == expected && stream.peakDecodedBytes() == 64, "Incorrect upload order or memory usage");
    rejects([&] { stream.enqueue(65, 1, [] { return Bytes(65); }, publish); });
    rejects([&] { stream.enqueue(16, 16, [] { return Bytes(16); }, publish); });
    std::thread outsider([&] { rejects([&] { stream.pump(); }); });
    outsider.join();
    for (int mode = 0; mode < 3; ++mode) {
        AssetStreamQueue bad(limits);
        bad.enqueue(8, 4, [mode] {
            if (!mode) throw std::runtime_error("Decode failed");
            return Bytes(mode == 1 ? 9 : 8);
        }, [](Slice) { throw std::runtime_error("Transfer failed"); });
        rejects([&] { drain(bad); });
        rejects([&] { bad.pump(); });
    }
    std::atomic<unsigned> submitted{0};
    {
        AssetStreamQueue cancelled(limits);
        cancelled.enqueue(64, 4, [] { return Bytes(64); }, [&](Slice) { ++submitted; });
        cancelled.enqueue(64, 4, [] { return Bytes(64); }, [&](Slice) { ++submitted; });
    }
    require(!submitted, "Cancellation published an incomplete batch");
    std::cout << "decoded=84 peak=64 frameBudget=13 alignment=4 workers=2\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
