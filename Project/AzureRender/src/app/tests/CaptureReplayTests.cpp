#include "app/CaptureReplayService.hpp"
#include "assets/image/ImageCodec.hpp"
#include "rhi/IGpuAllocator.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/RuntimeLifecycle.hpp"
#include "validation/ValidationService.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace {
using namespace azurerender;
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Bytes = std::vector<std::uint8_t>;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
template<class F> void rejects(F call, const char* message) {
    try { call(); } catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}

template<class T> T fakeHandle(std::uintptr_t id) {
    if constexpr (std::is_pointer_v<T>) return reinterpret_cast<T>(id);
    else return static_cast<T>(id);
}

struct Allocator final : rhi::IGpuAllocator {
    Bytes bytes;
    unsigned created = 0, destroyed = 0;
    rhi::GpuAllocatorStatistics counters{};
    rhi::GpuBuffer createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool mapped) override {
        check(mapped && usage == VK_BUFFER_USAGE_TRANSFER_DST_BIT, "Unexpected readback allocation");
        check(created == destroyed, "Old slot still live at resize");
        bytes.resize(static_cast<std::size_t>(size));
        rhi::GpuBuffer buffer;
        buffer.buffer = fakeHandle<VkBuffer>(++created);
        buffer.mapped = bytes.data();
        buffer.size = size;
        return buffer;
    }
    void destroyBuffer(rhi::GpuBuffer& buffer) noexcept override {
        ++destroyed;
        buffer = {};
    }
    rhi::GpuImage createImage(const VkImageCreateInfo&, bool) override { throw std::logic_error("Image"); }
    void destroyImage(rhi::GpuImage&) noexcept override {}
    rhi::GpuImage createImage2D(std::uint32_t, std::uint32_t, VkFormat, VkImageUsageFlags, std::uint32_t, bool)
        override { throw std::logic_error("Image"); }
    void flush(const rhi::GpuBuffer&, VkDeviceSize, VkDeviceSize) override {}
    void invalidate(const rhi::GpuBuffer&, VkDeviceSize, VkDeviceSize) override {}
    const rhi::GpuAllocatorStatistics& statistics() const noexcept override { return counters; }
};

void capture(const fs::path& root) {
    const auto frames = root / "sequence";
    Allocator allocator;
    CaptureReplayService service;
    service.configure({frames, {}, 2, 50, false});
    check(service.fixedStep() && service.frameDelta() == 0, "First step");
    check(service.advance(0) == 0 && service.frameDelta() == 0.02F, "Second step");
    check(service.advance(service.frameDelta()) == static_cast<double>(0.02F), "Frame time");
    service.request("same-frame");
    const auto rgba = VK_FORMAT_R8G8B8A8_UNORM;
    check(!service.acquire(allocator, {0, 2}, rgba) && !allocator.created, "Zero extent");
    rejects([&] { service.acquire(allocator, {1, 1}, VK_FORMAT_UNDEFINED); }, "Invalid format accepted");
    check(service.acquire(allocator, {1, 1}, rgba) != VK_NULL_HANDLE, "Borrow");
    service.cancelUnsubmitted();
    service.cancelUnsubmitted();
    check(service.needsReadback() && !service.captured(), "Failed submit counted");
    service.acquire(allocator, {1, 1}, rgba);
    check(allocator.created == 1, "Abandoned slot leaked");
    const Bytes first{10, 20, 30, 40};
    std::copy(first.begin(), first.end(), allocator.bytes.begin());
    rejects([&] { service.complete(root); }, "Unsubmitted readback accepted");
    service.submitted();
    service.cancelUnsubmitted();
    rejects([&] { service.acquire(allocator, {1, 1}, rgba); }, "Reused in-flight slot");
    service.complete(root);
    std::fill(allocator.bytes.begin(), allocator.bytes.end(), 0);
    rejects([&] { service.writeManifest("{}"); }, "Published before draining writer");
    service.acquire(allocator, {2, 1}, VK_FORMAT_B8G8R8A8_SRGB);
    check(allocator.created == 2 && allocator.destroyed == 1, "Resize retirement");
    const Bytes second{1, 2, 3, 4, 5, 6, 7, 8};
    std::copy(second.begin(), second.end(), allocator.bytes.begin());
    service.submitted();
    service.complete(root);
    service.finishWrites();
    check(service.done() && !service.needsReadback() && service.screenshots() == 2, "Sequence limit");
    check(!fs::exists(root / "same-frame.png"), "Duplicate screenshot");
    check(decodeImageFile(frames / "frame_000000.png").rgba8 == first, "Writer retained borrowed bytes");
    check(decodeImageFile(frames / "frame_000001.png").rgba8 == Bytes{3, 2, 1, 4, 7, 6, 5, 8}, "BGRA");
    service.writeManifest(Json{{"capturedFrames", service.captured()}}.dump());
    std::ifstream input(service.manifestPath());
    check(Json::parse(input).at("capturedFrames") == 2, "Manifest count");
    Bytes preview;
    check(service.acquire(allocator, {2, 1}, VK_FORMAT_B8G8R8A8_SRGB, true) != VK_NULL_HANDLE, "Preview-only readback");
    std::copy(second.begin(), second.end(), allocator.bytes.begin());
    service.submitted();
    service.complete(root, [&](VkExtent2D size, const std::uint8_t* rgba) {
        check(size.width == 2 && size.height == 1, "Preview extent");
        preview.assign(rgba, rgba + 8);
    });
    check(preview == Bytes{3, 2, 1, 4, 7, 6, 5, 8} && !service.needsReadback() &&
          service.screenshots() == 2 && service.captured() == 2, "Preview must not create a screenshot");
    service.request("one");
    service.acquire(allocator, {2, 1}, VK_FORMAT_R8G8B8A8_SRGB);
    service.submitted();
    service.complete(root);
    check(fs::exists(root / "one.png") && service.captured() == 2 && service.screenshots() == 3, "Single frame");
    service.releaseAfterIdle();
    service.releaseAfterIdle();
    check(allocator.destroyed == allocator.created, "Readback leaked");
    rejects([&] { service.configure({frames, {}, 1, 60, false}); }, "Nonempty output accepted");
    rejects([&] { service.configure({root / "one.png", {}, 1, 60, false}); }, "File output accepted");
    rejects([&] { service.configure({{}, {}, 0, 0, true}); }, "Zero fps accepted");
}

void writerFailure(const fs::path& root) {
    Allocator allocator;
    CaptureReplayService service;
    const auto output = root / "failed";
    service.configure({output, {}, 1, 60, false});
    fs::create_directory(output / "frame_000000.png");
    service.acquire(allocator, {1, 1}, VK_FORMAT_B8G8R8A8_UNORM);
    service.submitted();
    service.complete(root);
    rejects([&] { service.finishWrites(); }, "Async error lost");
    rejects([&] { service.writeManifest("{}"); }, "Published after failure");
    service.releaseAfterIdle();
    service.configure({});
    service.request("aborted");
    service.acquire(allocator, {1, 1}, VK_FORMAT_R8G8B8A8_SRGB);
    service.submitted();
    service.releaseAfterIdle();
    check(allocator.created == allocator.destroyed && !service.screenshots(), "Exit leaked submitted lease");
}

void replay(const fs::path& root) {
    const auto actions = root / "actions.json";
    std::ofstream(actions) << R"({"schemaVersion":1,"actions":[{"frame":3,"action":"focus","focused":true}]})";
    CaptureReplayService service;
    service.configure({{}, actions, 0, 60, true});
    service.registerProbes(std::make_unique<ObservationRegistry>(), {});
    check(service.query("engine.status") == "ready" && service.query("engine.screenshots") == 0, "Probes");
    rejects([&] { service.enqueue({{"action", "unknown"}}, 1); }, "Bad event accepted");
    check(!service.replaying() && service.hasInput(), "Rejected input changed queue");
    service.enqueue({{"action", "focus"}, {"focused", false}}, 1);
    check(service.query("engine.gameInputSource") == "replay", "Input source");
    RuntimeLifecycle runtime;
    runtime.loadScene({});
    runtime.start();
    GameRuntime game(runtime);
    Json report;
    service.apply(1, game, nullptr);
    service.apply(2, game, nullptr);
    service.appendReplayReport(report);
    check(report.at("replayedActions") == 1, "Consumed a future action");
    service.apply(3, game, nullptr);
    for (int i = 0; i != 8193; ++i) service.appendRouteFrame(i);
    service.appendReplayReport(report);
    check(report.at("replayedActions") == 2 && report.at("replayDelayedFrames") == 0, "Replay count");
    check(report.at("routeFrames").size() == 8192 && !service.acceptsRouteFrame(), "Route bound");
    const auto script = root / "probe.json";
    std::ofstream(script) << R"({"schemaVersion":1,"steps":[{"op":"screenshot","label":"probe"}]})";
    service.loadScript(script);
    for (unsigned i = 0; i != 3; ++i) service.pump(3);
    check(service.needsReadback() && service.probesComplete(), "Probe pump during zero extent");
    service.finishProbes(root / "probe-report.json", {{"mode", "test"}});
    service.stopProbes();
    check(!service.hasProbes(), "Probe teardown");
    rejects([&] { (void)service.query("engine.status"); }, "Read after stop");
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const auto root = std::filesystem::u8path(argv[1]) /
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        std::filesystem::create_directories(root);
        capture(root);
        writerFailure(root);
        replay(root);
        std::cout << "Capture, replay and probe checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
