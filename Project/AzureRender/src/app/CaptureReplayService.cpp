#include "app/CaptureReplayService.hpp"

#include "app/CaptureWriteQueue.hpp"
#include "app/HostValidationSession.hpp"
#include "assets/image/ImageEncoder.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "render/TransientResourcePool.hpp"
#include "runtime/GameInputReplay.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace azurerender {
namespace {
enum class Phase { Idle, Borrowed, Submitted };

GameInputReplay loadReplay(const std::filesystem::path& path) {
    if (path.empty()) return {};
    std::ifstream input(path);
    nlohmann::json actions;
    input >> actions;
    return GameInputReplay::parse(actions);
}

void writeReport(const std::filesystem::path& path, const std::string& contents) {
    std::ofstream output(path, std::ios::binary);
    output << contents;
    output.close();
    if (!output) throw std::runtime_error("Cannot write report: " + path.u8string());
}

bool isBgra(VkFormat format) {
    switch (format) {
    case VK_FORMAT_R8G8B8A8_UNORM:
    case VK_FORMAT_R8G8B8A8_SRGB: return false;
    case VK_FORMAT_B8G8R8A8_UNORM:
    case VK_FORMAT_B8G8R8A8_SRGB: return true;
    default: throw std::runtime_error("Screenshot only supports 8-bit RGBA/BGRA swapchain formats");
    }
}
} // namespace

struct CaptureReplayService::State {
    CaptureReplayConfig config;
    std::unique_ptr<TransientResourcePool> pool;
    rhi::IGpuAllocator* allocator = nullptr;
    TransientResourceLease lease{};
    Phase phase = Phase::Idle;
    VkExtent2D size{};
    std::uint64_t serial = 0;
    bool bgra = false;
    std::string label;
    CaptureWriteQueue writes{CaptureWriteQueue::writerCount(std::getenv("AZURERENDER_CAPTURE_WRITERS"))};
    PngCompression compression = PngCompression::Default;
    std::optional<GameInputReplay> replay;
    nlohmann::json route = nlohmann::json::array();
    std::unique_ptr<HostValidationSession> probes;
};

CaptureReplayService::CaptureReplayService() : state_(std::make_unique<State>()) {}
CaptureReplayService::~CaptureReplayService() {
    stopProbes();
    releaseAfterIdle();
}

void CaptureReplayService::configure(CaptureReplayConfig config) {
    if (state_->pool || state_->probes || state_->writes.pending())
        throw std::logic_error("Close the active capture session before configuring");
    if (!config.fps) throw std::invalid_argument("Capture frame rate must be positive");
    if (config.limit) {
        const auto& directory = config.sequenceDirectory;
        if (std::filesystem::exists(directory)) {
            if (!std::filesystem::is_directory(directory))
                throw std::runtime_error("Capture path is not a directory: " + directory.u8string());
            if (!std::filesystem::is_empty(directory))
                throw std::runtime_error("Capture directory must be empty: " + directory.u8string());
        } else if (!std::filesystem::create_directories(directory)) {
            throw std::runtime_error("Failed to create capture directory: " + directory.u8string());
        }
    }
    auto next = std::make_unique<State>();
    const char* mode = std::getenv("AZURERENDER_CAPTURE_PNG");
    if (config.limit && mode && std::string_view(mode) == "store") {
        next->compression = PngCompression::Store;
        RuntimeDiagnostics::instance().print("capture", "PNG sequence compression: store");
    }
    next->config = std::move(config);
    state_ = std::move(next);
    limit_ = state_->config.limit;
    fixedStep_ = sequence() || state_->config.fixedStep;
    step_ = 1.0F / static_cast<float>(state_->config.fps);
    hasActions_ = !state_->config.actions.empty();
    captured_ = screenshots_ = 0;
    started_ = requested_ = replaying_ = false;
    time_ = 0;
}

double CaptureReplayService::advance(float seconds) noexcept {
    started_ = true;
    time_ += seconds;
    return time_;
}

void CaptureReplayService::request(std::string label) {
    if (label.find_first_of("/\\") != std::string::npos || label == "." || label == "..")
        throw std::invalid_argument("Screenshot label must be a basename");
    state_->label = std::move(label);
    requested_ = true;
}

VkBuffer CaptureReplayService::acquire(rhi::IGpuAllocator& allocator, VkExtent2D size, VkFormat format, bool preview) {
    auto& s = *state_;
    if (s.phase != Phase::Idle) throw std::logic_error("Readback still active");
    if ((!needsReadback() && !preview) || !size.width || !size.height) return VK_NULL_HANDLE;
    const bool bgra = isBgra(format);
    if (std::numeric_limits<std::size_t>::max() / size.width / 4 < size.height)
        throw std::overflow_error("Screenshot byte count overflow");
    if (!s.pool) {
        s.pool = std::make_unique<TransientResourcePool>(allocator);
        s.allocator = &allocator;
    }
    if (s.allocator != &allocator) throw std::logic_error("Readback allocator changed before release");
    if (size.width != s.size.width || size.height != s.size.height) s.pool->trim();
    s.size = size;
    s.bgra = bgra;
    const auto bytes = static_cast<VkDeviceSize>(size.width) * size.height * 4;
    s.lease = s.pool->acquireBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, ++s.serial);
    s.phase = Phase::Borrowed;
    if (!s.lease.buffer.buffer || !s.lease.buffer.mapped) {
        cancelUnsubmitted();
        throw std::runtime_error("Capture requires a mapped readback buffer");
    }
    return s.lease.buffer.buffer;
}

void CaptureReplayService::cancelUnsubmitted() noexcept {
    auto& s = *state_;
    if (s.phase != Phase::Borrowed) return;
    s.pool->abandonFrame(s.lease.frame);
    s.lease = {};
    s.phase = Phase::Idle;
}

void CaptureReplayService::submitted() noexcept {
    if (state_->phase == Phase::Borrowed) state_->phase = Phase::Submitted;
}

void CaptureReplayService::complete(const std::filesystem::path& directory, const Preview& preview) {
    auto& s = *state_;
    if (s.phase != Phase::Submitted) throw std::logic_error("Readback requires a completed submission");
    const auto size = s.size;
    const auto bytes = static_cast<std::size_t>(size.width) * size.height * 4;
    const auto* mapped = static_cast<const std::uint8_t*>(s.lease.buffer.mapped);
    std::vector<std::uint8_t> pixels(mapped, mapped + bytes);
    s.pool->retireFrame(s.lease.frame);
    s.phase = Phase::Idle;
    s.lease = {};
    if (s.bgra) {
        for (std::size_t i = 0; i < bytes; i += 4) std::swap(pixels[i], pixels[i + 2]);
    }
    if (preview) preview(size, pixels.data());
    if (!needsReadback()) return;
    if (captured_ < limit_) {
        std::ostringstream filename;
        filename << "frame_" << std::setfill('0') << std::setw(6) << captured_ << ".png";
        auto path = s.config.sequenceDirectory / filename.str();
        s.writes.submit(bytes, [path, size, pixels = std::move(pixels), compression = s.compression] {
            writeRgba8Png(path, size.width, size.height, pixels.data(), compression);
        });
        ++captured_;
        if (captured_ == 1 || done() || captured_ % s.config.fps == 0)
            RuntimeDiagnostics::instance().print("capture", "Capture progress: " + std::to_string(captured_)
                + " / " + std::to_string(limit_));
    } else {
        finishWrites();
        std::filesystem::create_directories(directory);
        auto label = s.label;
        if (label.empty()) {
            const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            label = "capture_" + std::to_string(stamp);
        }
        const auto path = directory / std::filesystem::u8path(label + ".png");
        writeRgba8Png(path, size.width, size.height, pixels.data());
        if (s.label.empty()) RuntimeDiagnostics::instance().print("capture", "Screenshot saved: " + path.u8string());
    }
    ++screenshots_;
    s.label.clear();
    requested_ = false;
}

void CaptureReplayService::finishWrites() {
    state_->writes.finish();
}

void CaptureReplayService::releaseAfterIdle() noexcept {
    cancelUnsubmitted();
    auto& s = *state_;
    if (s.phase == Phase::Submitted) s.pool->retireFrame(s.lease.frame);
    s.phase = Phase::Idle;
    s.lease = {};
    try { finishWrites(); }
    catch (const std::exception& e) { std::fprintf(stderr, "Capture shutdown: %s\n", e.what()); }
    catch (...) { std::fputs("Capture shutdown: unknown writer error\n", stderr); }
    s.pool.reset();
    s.allocator = nullptr;
}

std::filesystem::path CaptureReplayService::manifestPath() const {
    return state_->config.sequenceDirectory / "capture_manifest.json";
}

void CaptureReplayService::writeManifest(const std::string& snapshot) const {
    if (!state_->writes.complete() || state_->phase != Phase::Idle || !sequence())
        throw std::logic_error("Complete all sequence writes before publishing the manifest");
    writeReport(manifestPath(), snapshot);
    RuntimeDiagnostics::instance().print("capture", "Capture manifest: " + manifestPath().u8string());
}

void CaptureReplayService::enqueue(const nlohmann::json& event, std::uint64_t frame) {
    auto& s = *state_;
    if (s.replay) {
        s.replay->enqueue(event, frame);
    } else {
        auto queue = loadReplay(s.config.actions);
        queue.enqueue(event, frame);
        s.replay = std::move(queue);
        replaying_ = true;
    }
}

void CaptureReplayService::apply(std::uint64_t frame, GameRuntime& game, LevelSession* levels) {
    if (!hasInput()) return;
    if (!state_->replay) {
        state_->replay = loadReplay(state_->config.actions);
        replaying_ = true;
    }
    state_->replay->apply(frame, game, levels);
}

std::size_t CaptureReplayService::routeFrames() const noexcept { return state_->route.size(); }

bool CaptureReplayService::acceptsRouteFrame() const noexcept {
    return replaying_ && state_->route.size() < 8192;
}

void CaptureReplayService::appendRouteFrame(nlohmann::json frame) {
    if (acceptsRouteFrame()) state_->route.push_back(std::move(frame));
}

void CaptureReplayService::appendReplayReport(nlohmann::json& report) const {
    report["routeFrames"] = state_->route;
    report["replayedActions"] = state_->replay ? state_->replay->consumed() : 0;
    report["replayDelayedFrames"] = state_->replay ? state_->replay->delayedFrames() : 0;
}

void CaptureReplayService::registerProbes(std::unique_ptr<ObservationRegistry> observations,
                                          ValidationCallbacks callbacks) {
    if (!observations || state_->probes) throw std::logic_error("Invalid probe registration");
    observations->add("engine.status", [] { return ObservationValue(std::string("ready")); });
    observations->add("engine.screenshots", [this] { return ObservationValue(static_cast<std::int64_t>(screenshots_)); });
    observations->add("engine.gameInputSource", [this] {
        return ObservationValue(std::string(replaying() ? "replay" : "window"));
    });
    callbacks.capture = [this](const nlohmann::json& input) {
        const auto label = input.value("label", std::string("validation"));
        if (label.empty() || label.size() > 128 ||
            label.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_") != std::string::npos)
            throw std::invalid_argument("Screenshot label requires a portable basename");
        request(label);
        return nlohmann::json{{"label", label}, {"scheduled", true}};
    };
    state_->probes = std::make_unique<HostValidationSession>(std::move(observations), std::move(callbacks));
}

void CaptureReplayService::loadScript(const std::filesystem::path& path) {
    if (!state_->probes) throw std::logic_error("No validation session");
    state_->probes->loadScript(path);
}

void CaptureReplayService::listen(ValidationEndpoint endpoint, const std::filesystem::path& output) {
    if (!state_->probes) throw std::logic_error("No validation session");
    state_->probes->listen(std::move(endpoint), output);
}

nlohmann::json CaptureReplayService::query(const std::string& name) const {
    if (!state_->probes) throw std::logic_error("No validation session");
    return state_->probes->observations().query(name);
}

void CaptureReplayService::pump(std::uint64_t frame) {
    if (state_->probes) state_->probes->pump(frame);
}

bool CaptureReplayService::hasProbes() const noexcept { return state_->probes != nullptr; }

bool CaptureReplayService::probesComplete() const {
    return !state_->probes || state_->probes->complete();
}

void CaptureReplayService::finishProbes(const std::filesystem::path& path, const nlohmann::json& metadata) {
    if (!state_->probes) return;
    if (!path.empty()) {
        auto report = state_->probes->report();
        report.update(metadata);
        writeReport(path, report.dump(2));
    }
    state_->probes->stop();
    if (!state_->probes->report().at("passed").get<bool>()) throw std::runtime_error("Validation script failed");
}

void CaptureReplayService::stopProbes() {
    if (state_->probes) state_->probes->stop();
    state_->probes.reset();
}
} // namespace azurerender
